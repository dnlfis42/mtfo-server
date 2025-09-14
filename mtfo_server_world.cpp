#include "mtfo_server_world.h"

#include "mtfo_server_character.h"
#include "mtfo_server_config.h"
#include "mtfo_server_content.h"
#include "mtfo_server_msg_pool.h"
#include "mtfo_server_network.h"
#include "mtfo_server_proxy.h"
#include "mtfo_server_session.h"

#include "object_pool.h"
#include "runtime_profiler.h"
#include "serialize_buffer.h"
#include "simple_logger.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <conio.h>
#include <timeapi.h>

#include <cstdlib>

#include <list>
#include <unordered_map>
#include <unordered_set>

#pragma comment(lib, "Winmm.lib")

namespace mtfo
{
	namespace server
	{
		namespace world
		{
			Proxy proxy;
			Content content;

			ObjectPool<Character> character_pool;
			std::unordered_map<unsigned int, Character*> character_map;

			std::list<Character*> sector_2d[SECTOR_ROW][SECTOR_COL];

			// 모니터 용도
			unsigned int tps = 0; // tick per second
			DWORD max_delay_time = 0;
			unsigned int total_sync_cnt = 0;

			DWORD start_tick_time;
			DWORD cur_time;

			unsigned int is_running = 1;

			int quadrant = 0;

			bool control_mode = false;

			void delete_character_sector(Character* character, int sector_key, SerializeBuffer* msg);
			void create_character_sector(Character* character, int sector_key, SerializeBuffer* msg);

			void sector_around(SectorAround& around, SectorPos pos);
			void sector_left_arc(SectorAround& around, SectorPos pos);
			void sector_right_arc(SectorAround& around, SectorPos pos);

			int run()
			{
				if (int ret = startup(); ret != 0)
				{
					return ret;
				}

				start_tick_time = timeGetTime();

				DWORD fixed_tick_time = start_tick_time;
				DWORD fixed_monitor_time = start_tick_time;
				DWORD last_update_time = start_tick_time;
				DWORD elapsed;

				int loop_cnt = 0;

				fixed_tick_time -= MSPT;

				while (is_running)
				{
					PROFILE_BEGIN(L"TICK");

					network::io_proc();

					++tps;

					cur_time = timeGetTime();

					elapsed = cur_time - last_update_time;
					if (elapsed > max_delay_time)
					{
						max_delay_time = elapsed;
					}

					loop_cnt = (cur_time - fixed_tick_time) / MSPT;

					if (loop_cnt > 0)
					{
						last_update_time = cur_time;

						update(loop_cnt);

						fixed_tick_time += MSPT * loop_cnt;
					}

					control();

					cur_time = timeGetTime();
					if (cur_time - fixed_monitor_time >= MSPM)
					{
						monitor();

						fixed_monitor_time += MSPM;
					}

					elapsed = timeGetTime() - fixed_tick_time;
					if (elapsed < MSPT)
					{
						Sleep(MSPT - elapsed);
					}

					PROFILE_END(L"TICK");
				}

				return cleanup();
			}

			void stop(const wchar_t* caller, int line)
			{
				LOG_SYS(L"SERVER", L"server stopped: caller=%s line=%d", caller, line);
				is_running = 0;
			}

			int startup()
			{
				int ret = 0;
				int shift = 0;

				timeBeginPeriod(1);

				LOG_INIT_ERR;

				LOG_SYS(L"STARTUP", L"set config: tps=%-2u seed=%-5u port=%-5u SECTOR SIZE=%d",
					TPS, SEED, SERVER_PORT, SECTOR_SIZE);

				srand(SEED);

				if (!content.init(&proxy))
				{
					ret += 1 << shift;
				}
				++shift;

				if (!network::init(&content))
				{
					ret += 1 << shift;
				}
				++shift;

				return ret;
			}

			int cleanup()
			{
				int ret = 0;
				int shift = 0;

				if (!network::cleanup())
				{
					ret += 1 << shift;
				}
				++shift;

				if (!content.cleanup())
				{
					ret += 1 << shift;
				}
				++shift;

				timeEndPeriod(1);

				return ret;
			}

			void control()
			{
				PROFILE_FUNC(L"CONTROL");

				wint_t key;
				if (_kbhit())
				{
					key = _getwch();

					if (L'u' == key || L'U' == key)
					{
						control_mode = true;
					}
					else if (L'l' == key || L'L' == key)
					{
						control_mode = false;
					}
					else if (control_mode && (L'k' == key || L'K' == key))
					{
						SERVER_STOP;
					}
				}
			}

			void monitor()
			{
				DWORD time_passed = cur_time - start_tick_time;

				wprintf(L"==============[MONITOR]==============\n"
					L" TIME PASSED  |      %12u ms\n"
					L" TPS     MDT  | %-7u %u\n"
					L" CONTROL MODE | %d | 0=LOCK 1=UNLOCK\n"
					L" L-LOCK U-UNLOCK K-KILL\n"
					L"=====================================\n",
					time_passed,
					tps, max_delay_time,
					control_mode);

				if (tps < 10)
				{
					LOG_SYS(L"MONITOR", L"tps under 10: tps=%u", tps);
				}

				if (max_delay_time > 250)
				{
					LOG_SYS(L"MONITOR", L"max delay time over 250: mdt=%u", max_delay_time);
				}

				tps = 0;
				max_delay_time = 0;
			}

			Character* find(unsigned int id)
			{
				auto it = character_map.find(id);
				if (it == character_map.end())
				{
					LOG_ERR(L"CHARACTER_FIND", L"character map find failed: id=%u", id);

					return nullptr;
				}

				return it->second;
			}

			void update(int loop_cnt)
			{
				PROFILE_FUNC(L"UPDATE");

				short x;
				short y;
				bool is_moved;

				SerializeBuffer* msg = msg_pool.alloc();
				if (msg == nullptr)
				{
					LOG_ERR(L"UPDATE", L"msg pool allocation failed");
					SERVER_STOP;
					return;
				}

				for (auto& it : character_map)
				{
					Character* character = it.second;

					if (character->hp <= 0)
					{
						network::reserve_disconnect(character->session);
						continue;
					}

					DWORD delta_time = cur_time - character->session->last_rcvd_time;
					if (delta_time > RECV_TIMEOUT)
					{
						LOG_DBG(L"UPDATE", L"session recv timeout: id=%u time=%u", character->id, delta_time);
						network::reserve_disconnect(character->session);
						continue;
					}

					is_moved = true;

					switch (character->direction)
					{
					case DIR_LL:
						x = character->pos.x - (DELTA_X * loop_cnt);

						if (x <= LEFT)
						{
							x = LEFT;
						}

						character->pos.x = x;
						break;
					case DIR_UL:
						x = character->pos.x - (DELTA_X * loop_cnt);
						y = character->pos.y - (DELTA_Y * loop_cnt);

						if (x <= LEFT)
						{
							x = LEFT;
							y = character->pos.y;
						}

						if (y <= TOP)
						{
							x = character->pos.x;
							y = TOP;
						}

						character->pos.x = x;
						character->pos.y = y;
						break;
					case DIR_UU:
						y = character->pos.y - (DELTA_Y * loop_cnt);

						if (y <= TOP)
						{
							y = TOP;
						}

						character->pos.y = y;
						break;
					case DIR_UR:
						x = character->pos.x + (DELTA_X * loop_cnt);
						y = character->pos.y - (DELTA_Y * loop_cnt);

						if (x >= RIGHT)
						{
							x = RIGHT - 1;
							y = character->pos.y;
						}

						if (y <= TOP)
						{
							x = character->pos.x;
							y = TOP;
						}

						character->pos.x = x;
						character->pos.y = y;
						break;
					case DIR_RR:
						x = character->pos.x + (DELTA_X * loop_cnt);

						if (x >= RIGHT)
						{
							x = RIGHT - 1;
						}

						character->pos.x = x;
						break;
					case DIR_DR:
						x = character->pos.x + (DELTA_X * loop_cnt);
						y = character->pos.y + (DELTA_Y * loop_cnt);

						if (x >= RIGHT)
						{
							x = RIGHT - 1;
							y = character->pos.y;
						}

						if (y >= BOTTOM)
						{
							x = character->pos.x;
							y = BOTTOM - 1;
						}

						character->pos.x = x;
						character->pos.y = y;
						break;
					case DIR_DD:
						y = character->pos.y + (DELTA_Y * loop_cnt);

						if (y >= BOTTOM)
						{
							y = BOTTOM - 1;
						}

						character->pos.y = y;
						break;
					case DIR_DL:
						x = character->pos.x - (DELTA_X * loop_cnt);
						y = character->pos.y + (DELTA_Y * loop_cnt);

						if (x <= LEFT)
						{
							x = LEFT;
							y = character->pos.y;
						}

						if (y >= BOTTOM)
						{
							x = character->pos.x;
							y = BOTTOM - 1;
						}

						character->pos.x = x;
						character->pos.y = y;
						break;
					case DIR_XX:
						is_moved = false;
						break;
					}

					if (is_moved)
					{
						SectorPos cur_sector;
						cur_sector.row = character->pos.y / SECTOR_SIZE;
						cur_sector.col = character->pos.x / SECTOR_SIZE;

						if (character->sector_pos.key != cur_sector.key)
						{
							update_sector(character, cur_sector, msg);
						}
					}
				}

				if (!msg_pool.dealloc(msg))
				{
					LOG_ERR(L"UPDATE", L"msg pool deallocation failed");
					SERVER_STOP;
				}
			}

			void update_sector(Character* character, SectorPos cur_pos, SerializeBuffer* msg)
			{
				PROFILE_FUNC(L"UPDATE SECTOR");

				SectorPos old_pos;
				old_pos.key = character->sector_pos.key;

				character->sector_pos.key = cur_pos.key;

				sector_2d[old_pos.row][old_pos.col].remove(character);
				sector_2d[cur_pos.row][cur_pos.col].push_back(character);

				SectorAround old_around;
				sector_around(old_around, old_pos);

				SectorAround cur_around;
				sector_around(cur_around, cur_pos);

				std::unordered_set<int> old_sector_set;
				std::unordered_set<int> cur_sector_set;

				for (int i = 0; i < old_around.cnt; ++i)
				{
					old_sector_set.insert(old_around.around[i].key);
				}

				for (int i = 0; i < cur_around.cnt; ++i)
				{
					cur_sector_set.insert(cur_around.around[i].key);
				}

				for (int key : old_sector_set)
				{
					if (!cur_sector_set.erase(key))
					{
						delete_character_sector(character, key, msg);
					}
				}

				for (int key : cur_sector_set)
				{
					create_character_sector(character, key, msg);
				}
			}

			void create_character(Session* session, SerializeBuffer* msg)
			{
				PROFILE_FUNC(L"CREATE CHARACTER");

				do
				{
					Character* character = character_pool.alloc();
					if (character == nullptr)
					{
						LOG_ERR(L"CREATE_CHARACTER", L"character pool allocation failed");
						SERVER_STOP;
						break;
					}

					short x = (rand() % HALF_RIGHT) + (HALF_RIGHT * (quadrant % 2));
					short y = (rand() % HALF_BOTTOM) + (HALF_BOTTOM * (quadrant / 2));
					quadrant = (quadrant + 1) % 4;

					short row = y / SECTOR_SIZE;
					short col = x / SECTOR_SIZE;

					character->session = session;
					character->id = session->id;
					character->pos.x = x;
					character->pos.y = y;
					character->direction = DIR_XX;
					character->facing = DIR_RR;
					character->hp = DEFAULT_HP;
					character->is_valid = true;
					character->sector_pos = { row, col };

					character_map[character->id] = character;

					sector_2d[row][col].push_back(character);

					proxy.mp_sc_create_my_character(msg,
						character->id, character->facing, character->pos.x, character->pos.y, character->hp);
					network::send_unicast(session, msg);

					SectorAround around;
					sector_around(around, character->sector_pos);

					for (int i = 0; i < around.cnt; ++i)
					{
						short sector_row = around.around[i].row;
						short sector_col = around.around[i].col;

						// 주변 섹터 9개에 남들에게 내가 왔다고 보내기
						proxy.mp_sc_create_other_character(msg,
							character->id, character->facing, character->pos.x, character->pos.y, character->hp);

						for (auto other : sector_2d[sector_row][sector_col])
						{
							if (other == character)
							{
								continue;
							}

							network::send_unicast(other->session, msg);
						}

						for (auto other : sector_2d[sector_row][sector_col])
						{
							if (other == character)
							{
								continue;
							}

							proxy.mp_sc_create_other_character(msg,
								other->id, other->facing, other->pos.x, other->pos.y, other->hp);
							network::send_unicast(session, msg);

							if (other->direction != DIR_XX)
							{
								proxy.mp_sc_move_start(msg,
									other->id, other->direction, other->pos.x, other->pos.y);
								network::send_unicast(session, msg);
							}
						}
					}
				} while (false);
			}

			void delete_character(Session* session, SerializeBuffer* msg)
			{
				PROFILE_FUNC(L"DELETE CHARACTER");

				unsigned int id = session->id;

				auto it = character_map.find(id);
				if (it == character_map.end())
				{
					LOG_ERR(L"DELETE_CHARACTER", L"character map find failed: id=%u", id);
					SERVER_STOP;
					return;
				}

				Character* character = it->second;

				proxy.mp_sc_delete_character(msg, id);
				send_around(character->sector_pos, msg, session);

				sector_2d[character->sector_pos.row][character->sector_pos.col].remove(character);
				character_map.erase(id);

				if (!character_pool.dealloc(character))
				{
					LOG_ERR(L"DELETE_CHARACTER", L"character pool deallocation failed");
					SERVER_STOP;
				}
			}

			void create_character_sector(Character* character, int sector_key, SerializeBuffer* msg)
			{
				PROFILE_FUNC(L"CREATE CHARACTER SECTOR");

				SectorPos pos;
				pos.key = sector_key;

				proxy.mp_sc_create_other_character(msg,
					character->id, character->facing, character->pos.x, character->pos.y, character->hp);
				send_sector(pos, msg, character->session);

				if (character->direction != DIR_XX)
				{
					proxy.mp_sc_move_start(msg,
						character->id, character->direction, character->pos.x, character->pos.y);
					send_sector(pos, msg, character->session);
				}

				for (auto other : sector_2d[pos.row][pos.col])
				{
					if (other == character)
					{
						continue;
					}

					proxy.mp_sc_create_other_character(msg,
						other->id, other->facing, other->pos.x, other->pos.y, other->hp);
					network::send_unicast(character->session, msg);

					if (other->direction != DIR_XX)
					{
						proxy.mp_sc_move_start(msg,
							other->id, other->direction, other->pos.x, other->pos.y);
						network::send_unicast(character->session, msg);
					}
				}
			}

			void delete_character_sector(Character* character, int sector_key, SerializeBuffer* msg)
			{
				PROFILE_FUNC(L"DELETE CHARACTER SECTOR");

				SectorPos pos;
				pos.key = sector_key;

				proxy.mp_sc_delete_character(msg, character->id);
				send_sector(pos, msg, character->session);

				for (auto other : sector_2d[pos.row][pos.col])
				{
					if (other == character)
					{
						continue;
					}

					proxy.mp_sc_delete_character(msg, other->id);
					network::send_unicast(character->session, msg);
				}
			}

			void check_damage(Character* character, SerializeBuffer* msg, Pos range, char damage)
			{
				PROFILE_FUNC(L"CHECK DAMAGE");

				SectorAround around;
				bool hitted = false;

				short row;
				short col;

				if (character->facing == DIR_LL)
				{
					sector_left_arc(around, character->sector_pos);

					for (int i = 0; i < around.cnt; ++i)
					{
						row = around.around[i].row;
						col = around.around[i].col;

						for (auto other : sector_2d[row][col])
						{
							if (other == character)
							{
								continue;
							}

							if (character->pos.x < other->pos.x || other->pos.x + range.x < character->pos.x)
							{
								continue;
							}

							if (abs(character->pos.y - other->pos.y) > range.y)
							{
								continue;
							}

							other->hp -= damage;

							proxy.mp_sc_damage(msg, character->id, other->id, other->hp);
							send_around(other->sector_pos, msg, nullptr);

							hitted = true;
							break;
						}

						if (hitted)
						{
							break;
						}
					}

				}
				else
				{
					sector_right_arc(around, character->sector_pos);

					for (int i = 0; i < around.cnt; ++i)
					{
						row = around.around[i].row;
						col = around.around[i].col;

						for (auto other : sector_2d[row][col])
						{
							if (other == character)
							{
								continue;
							}

							if (other->pos.x < character->pos.x || character->pos.x + range.x < other->pos.x)
							{
								continue;
							}

							if (abs(character->pos.y - other->pos.y) > range.y)
							{
								continue;
							}

							other->hp -= damage;

							proxy.mp_sc_damage(msg, character->id, other->id, other->hp);
							send_around(other->sector_pos, msg, nullptr);

							hitted = true;
							break;
						}

						if (hitted)
						{
							break;
						}
					}
				}
			}

			void sector_around(SectorAround& around, SectorPos pos)
			{
				int cnt = 0;

				for (short r = -1; r <= 1; ++r)
				{
					short tr = pos.row + r;

					if (tr < 0 || tr >= SECTOR_ROW)
					{
						continue;
					}

					for (short c = -1; c <= 1; ++c)
					{
						short tc = pos.col + c;

						if (tc < 0 || tc >= SECTOR_COL)
						{
							continue;
						}

						around.around[cnt++] = { tr,tc };
					}
				}

				around.cnt = cnt;
			}

			void sector_left_arc(SectorAround& around, SectorPos pos)
			{
				int cnt = 0;

				for (short r = -1; r <= 1; ++r)
				{
					short tr = pos.row + r;

					if (tr < 0 || tr >= SECTOR_ROW)
					{
						continue;
					}

					for (short c = -1; c <= 0; ++c)
					{
						short tc = pos.col + c;

						if (tc < 0 || tc >= SECTOR_COL)
						{
							continue;
						}

						around.around[cnt++] = { tr,tc };
					}
				}

				around.cnt = cnt;
			}

			void sector_right_arc(SectorAround& around, SectorPos pos)
			{
				int cnt = 0;

				for (short r = -1; r <= 1; ++r)
				{
					short tr = pos.row + r;

					if (tr < 0 || tr >= SECTOR_ROW)
					{
						continue;
					}

					for (short c = 0; c <= 1; ++c)
					{
						short tc = pos.col + c;

						if (tc < 0 || tc >= SECTOR_COL)
						{
							continue;
						}

						around.around[cnt++] = { tr,tc };
					}
				}

				around.cnt = cnt;
			}

			void send_sector(SectorPos pos, SerializeBuffer* msg, Session* exclude)
			{
				for (auto other : sector_2d[pos.row][pos.col])
				{
					if (other->session == exclude)
					{
						continue;
					}

					network::send_unicast(other->session, msg);
				}
			}

			void send_around(SectorPos pos, SerializeBuffer* msg, Session* exclude)
			{
				SectorAround around;
				sector_around(around, pos);

				for (int i = 0; i < around.cnt; ++i)
				{
					send_sector(around.around[i], msg, exclude);
				}
			}
		}
	}
}