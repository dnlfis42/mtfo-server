#include "mtfo_server_network.h"

#include "mtfo_server_config.h"
#include "mtfo_server_msg_pool.h"
#include "mtfo_server_session.h"
#include "mtfo_server_stub.h"
#include "mtfo_server_world.h"

#include "object_pool.h"
#include "ring_buffer.h"
#include "runtime_profiler.h"
#include "serialize_buffer.h"
#include "simple_logger.h"

#include <WinSock2.h>
#include <ws2def.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <timeapi.h>

#include <unordered_map>
#include <vector>

#pragma comment(lib, "Winmm.lib")
#pragma comment(lib, "Ws2_32.lib")

namespace mtfo
{
	namespace server
	{
		namespace network
		{
			Stub* stub;

			ObjectPool<Session> session_pool;

			std::unordered_map<unsigned int, Session*> session_map;

			std::vector<Session*> select_arr(FD_SETSIZE);
			int select_idx;

			std::vector<Session*> release_arr(MAX_CLIENT_CNT);
			int release_cnt;

			SOCKET listen_sock = INVALID_SOCKET;
			TIMEVAL timeout{ 0,0 };

			unsigned int aps = 0;
			unsigned int rps = 0;
			unsigned int rmps = 0;
			unsigned int smps = 0;

			unsigned int cur_sync_cnt = 0;

			void accept_proc();
			void select_proc(fd_set& read_fds, fd_set& write_fds);
			void recv_proc(Session* session);
			void send_proc(Session* session);
			void release_proc();

			bool init(Stub* ptr)
			{
				do
				{
					stub = ptr;

					WSADATA wsa_data;
					int ret = WSAStartup(MAKEWORD(2, 2), &wsa_data);
					if (ret != 0)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"WSAStartup() failed: error code=%d", WSAGetLastError());
						break;
					}

					listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
					if (listen_sock == INVALID_SOCKET)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"listen socket creation failed: error code=%d", WSAGetLastError());
						break;
					}

					SOCKADDR_IN server_addr;
					ZeroMemory(&server_addr, sizeof(server_addr));
					server_addr.sin_family = AF_INET;
					server_addr.sin_port = htons(SERVER_PORT);
					server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
					if (bind(listen_sock,
						reinterpret_cast<SOCKADDR*>(&server_addr),
						sizeof(server_addr)) == SOCKET_ERROR)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"bind failed: error code=%d", WSAGetLastError());
						break;
					}

					LINGER linger_opt{ 1,0 };
					if (setsockopt(listen_sock,
						SOL_SOCKET, SO_LINGER,
						reinterpret_cast<char*>(&linger_opt), sizeof(linger_opt))
						== SOCKET_ERROR)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"setsockopt SO_LINGER failed: error code=%d", WSAGetLastError());
						break;
					}

					int nagle_off = 1;
					if (setsockopt(listen_sock,
						IPPROTO_TCP, TCP_NODELAY,
						reinterpret_cast<char*>(&nagle_off), sizeof(nagle_off))
						== SOCKET_ERROR)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"setsockopt TCP_NODELAY failed: error code=%d", WSAGetLastError());
						break;
					}

					u_long ioctl_mode = 1;
					if (ioctlsocket(listen_sock, FIONBIO, &ioctl_mode) == SOCKET_ERROR)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"ioctlsocket() failed: error code=%d", WSAGetLastError());
						break;
					}

					if (listen(listen_sock, SOMAXCONN_HINT(65535)) == SOCKET_ERROR)
					{
						LOG_ERR(L"NETWORK_INIT",
							L"listen() failed: error code=%d", WSAGetLastError());
						break;
					}

					LOG_SYS(L"NETWORK_INIT", L"network initilization complete");

					return true;
				} while (false);

				LOG_SYS(L"NETWORK_INIT", L"network initilization failed");

				return false;
			}

			bool cleanup()
			{
				return true;
			}

			void io_proc()
			{
				PROFILE_FUNC(L"IO PROC");

				fd_set read_fds;
				fd_set write_fds;

				do
				{
					release_proc();

					FD_ZERO(&read_fds);
					FD_SET(listen_sock, &read_fds);

					int r_select = select(0, &read_fds, nullptr, nullptr, &timeout);
					if (r_select == SOCKET_ERROR)
					{
						LOG_ERR(L"IOPROC", L"select() failed: error code=%d", WSAGetLastError());
						SERVER_STOP;
						break;
					}

					if (FD_ISSET(listen_sock, &read_fds))
					{
						accept_proc();
					}

					if (session_map.empty())
					{
						break;
					}

					FD_ZERO(&read_fds);
					FD_ZERO(&write_fds);

					select_idx = 0;

					for (auto& it : session_map)
					{
						Session* session = it.second;

						FD_SET(session->sock, &read_fds);

						if (!session->send_q.empty())
						{
							FD_SET(session->sock, &write_fds);
						}

						select_arr[select_idx++] = session;

						if (select_idx == FD_SETSIZE)
						{
							select_proc(read_fds, write_fds);
							select_idx = 0;
						}
					}

					if (select_idx != 0)
					{
						select_proc(read_fds, write_fds);
					}
				} while (false);
			}

			void accept_proc()
			{
				PROFILE_FUNC(L"ACCEPT PROC");

				SOCKET client_sock;
				SOCKADDR_IN client_addr;
				int addr_len = sizeof(client_addr);

				int e_accept;

				SerializeBuffer* msg = msg_pool.alloc();
				if (msg == nullptr)
				{
					LOG_ERR(L"ACCEPTPROC", L"msg pool allocation failed");
					SERVER_STOP;
					return;
				}

				while (true)
				{
					client_sock = accept(listen_sock, reinterpret_cast<SOCKADDR*>(&client_addr), &addr_len);
					if (client_sock == INVALID_SOCKET)
					{
						e_accept = WSAGetLastError();
						if (e_accept != WSAEWOULDBLOCK)
						{
							LOG_ERR(L"ACCEPTPROC", L"accept() failed: error code=%d", e_accept);
							SERVER_STOP;
						}
						break;
					}

					Session* session = session_pool.alloc();
					if (session == nullptr)
					{
						LOG_ERR(L"ACCEPTPROC", L"session pool allocation failed");
						SERVER_STOP;
						break;
					}

					session->id = unique_id();
					session->is_valid = 1;
					session->sock = client_sock;
					session->recv_q.clear();
					session->send_q.clear();
					session->last_rcvd_time = timeGetTime();

					session_map[session->id] = session;

					++aps;

					world::create_character(session, msg);
				}

				if (!msg_pool.dealloc(msg))
				{
					LOG_ERR(L"ACCEPTPROC", L"msg pool deallocation failed");
					SERVER_STOP;
				}
			}

			void select_proc(fd_set& read_fds, fd_set& write_fds)
			{
				PROFILE_FUNC(L"SELECT PROC");

				if (select_idx > FD_SETSIZE)
				{
					__debugbreak();
				}

				int r_select = select(0, &read_fds, &write_fds, nullptr, &timeout);
				if (r_select == SOCKET_ERROR)
				{
					LOG_ERR(L"SELECTPROC", L"select() failed: error code=%d", WSAGetLastError());
					SERVER_STOP;
					return;
				}

				for (int i = 0; i < select_idx; ++i)
				{
					if (FD_ISSET(select_arr[i]->sock, &read_fds))
					{
						recv_proc(select_arr[i]);
					}

					if (FD_ISSET(select_arr[i]->sock, &write_fds))
					{
						send_proc(select_arr[i]);
					}
				}

				FD_ZERO(&read_fds);
				FD_ZERO(&write_fds);
			}

			void recv_proc(Session* session)
			{
				PROFILE_FUNC(L"RECV PROC");

				if (session->is_valid == 0)
				{
					return;
				}

				RingBuffer& rq = session->recv_q;

				int r_recv = recv(session->sock, rq.write_pos(), static_cast<int>(rq.direct_write_size()), 0);
				if (r_recv > 0)
				{
					size_t r_mwp = rq.move_write_pos(r_recv);
					if (r_mwp != r_recv)
					{
						reserve_disconnect(session);

						LOG_ERR(L"RECVPROC", L"rq.move_write_pos() failed: id=%u expected=%d result=%zu",
							session->id, r_recv, r_mwp);
					}
					else
					{
						Header header;

						SerializeBuffer* msg = msg_pool.alloc();
						if (msg == nullptr)
						{
							LOG_ERR(L"RECVPROC", L"msg pool allocation failed");
							SERVER_STOP;
							return;
						}

						size_t size = rq.size();

						while (size >= sizeof(header))
						{
							size_t r_pk = rq.peek(reinterpret_cast<char*>(&header), sizeof(header));
							if (r_pk != sizeof(header))
							{
								reserve_disconnect(session);

								LOG_ERR(L"RECVPROC", L"rq.peek(header) failed: id=%u expected=%zu result=%zu",
									session->id, sizeof(header), r_pk);

								break;
							}

							if (size < sizeof(header) + header.size)
							{
								break;
							}

							size_t r_mrp = rq.move_read_pos(sizeof(header));
							if (r_mrp != sizeof(header))
							{
								reserve_disconnect(session);

								LOG_ERR(L"RECVPROC", L"rq.move_head failed: id=%u expected=%zu result=%zu",
									session->id, sizeof(header), r_mrp);

								break;
							}

							msg->clear();

							size_t r_read = rq.read(msg->read_pos(), header.size);
							if (r_read != header.size)
							{
								reserve_disconnect(session);

								LOG_ERR(L"RECVPROC", L"rq.dequeue failed: id=%u expected=%u result=%zu",
									session->id, header.size, r_read);

								break;
							}

							size_t r_msg_mwp = msg->move_write_pos(r_read);
							if (r_msg_mwp != r_read)
							{
								reserve_disconnect(session);

								LOG_ERR(L"RECVPROC",
									L"msg.move_tail failed: id=%u expected=%zu result=%zu",
									session->id, r_read, r_msg_mwp);

								break;
							}

							++rmps;

							size = rq.size();

							if (stub->dispatch(session, header.type, msg))
							{
								session->last_rcvd_time = timeGetTime();
							}
							else
							{
								reserve_disconnect(session);
								LOG_ERR(L"RECVPROC", L"dispatch failed: id=%u rq.use_size=%zu",
									session->id, size);
								break;
							}
						}

						if (!msg_pool.dealloc(msg))
						{
							reserve_disconnect(session);
							LOG_ERR(L"RECVPROC", L"msg pool deallocation failed");
							SERVER_STOP;
						}
					}
				}
				else if (r_recv == 0)
				{
					reserve_disconnect(session);
					LOG_DBG(L"RECVPROC", L"client connection closed: id=%u", session->id);
				}
				else
				{
					int e_recv = WSAGetLastError();
					if (e_recv != WSAEWOULDBLOCK)
					{
						reserve_disconnect(session);

						if (e_recv != WSAECONNABORTED && e_recv != WSAECONNRESET)
						{
							LOG_ERR(L"RECVPROC", L"recv() failed: error code=%d", e_recv);
						}
					}
				}
			}

			void send_proc(Session* session)
			{
				PROFILE_FUNC(L"SEND PROC");

				if (session->is_valid == 0)
				{
					return;
				}

				RingBuffer& sq = session->send_q;

				int r_send = send(session->sock, sq.read_pos(), static_cast<int>(sq.direct_read_size()), 0);
				if (r_send != SOCKET_ERROR)
				{
					size_t r_mrp = sq.move_read_pos(r_send);
					if (r_mrp != r_send)
					{
						reserve_disconnect(session);

						LOG_ERR(L"SENDPROC", L"sq.move_head failed: expected=%d result=%zu", r_send, r_mrp);
					}
				}
				else
				{
					int e_send = WSAGetLastError();
					if (e_send != WSAEWOULDBLOCK)
					{
						reserve_disconnect(session);

						if (e_send != WSAECONNABORTED && e_send != WSAECONNRESET)
						{
							LOG_ERR(L"SENDPROC", L"send() failed: error code=%d", e_send);
						}
					}
				}
			}

			void release_proc()
			{
				PROFILE_FUNC(L"RELEASE PROC");

				SerializeBuffer* msg = msg_pool.alloc();
				if (msg == nullptr)
				{
					LOG_ERR(L"RELEASEPROC", L"msg pool allocation failed");
					SERVER_STOP;
					return;
				}

				for (int i = 0; i < release_cnt; ++i)
				{
					Session* session = release_arr[i];

					world::delete_character(session, msg);

					closesocket(session->sock);

					session_map.erase(session->id);

					if (!session_pool.dealloc(session))
					{
						LOG_ERR(L"RELEASEPROC", L"session pool deallocation failed");
						SERVER_STOP;
						break;
					}

					++rps;
				}

				if (!msg_pool.dealloc(msg))
				{
					LOG_ERR(L"RELEASEPROC", L"msg pool deallocation failed");
					SERVER_STOP;
				}

				release_cnt = 0;
			}

			void reserve_disconnect(Session* session)
			{
				if (session->is_valid == 1)
				{
					session->is_valid = 0;
					release_arr[release_cnt++] = session;
				}
			}

			void send_unicast(Session* session, SerializeBuffer* msg)
			{
				RingBuffer& sq = session->send_q;

				size_t msg_size = msg->size();
				size_t r_write = sq.write(msg->read_pos(), msg_size);
				if (r_write != msg_size)
				{
					reserve_disconnect(session);

					LOG_ERR(L"SEND_UNICAST", L"sq.write() failed: id=%u expected=%zu result=%zu",
						session->id, msg_size, r_write);
				}
				else
				{
					++smps;
				}
			}

			unsigned int unique_id()
			{
				static unsigned int id = 1;

				return id++;
			}
		}
	}
}