#pragma once

#include "mtfo_server_stub.h"
#include "mtfo_server_session.h"
#include "mtfo_server_proxy.h"

#include "serialize_buffer.h"

namespace mtfo
{
	namespace server
	{
		class Content : public Stub
		{
		public:
			virtual ~Content() {}

		public:
			bool init(Proxy* ptr);
			bool cleanup();

		public:
			bool cs_move_start(Session* session, SerializeBuffer* msg) override;
			bool cs_move_stop(Session* session, SerializeBuffer* msg) override;
			bool cs_attack_1(Session* session, SerializeBuffer* msg) override;
			bool cs_attack_2(Session* session, SerializeBuffer* msg) override;
			bool cs_attack_3(Session* session, SerializeBuffer* msg) override;
			bool cs_echo(Session* session, SerializeBuffer* msg) override;

		private:
			Proxy* _proxy = nullptr;
		};
	}
}