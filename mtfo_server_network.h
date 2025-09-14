#pragma once

#include "mtfo_server_stub.h"
#include "mtfo_server_session.h"

#include "serialize_buffer.h"

namespace mtfo
{
	namespace server
	{
		namespace network
		{
			bool init(Stub* stub);
			bool cleanup();

			void io_proc();

			void reserve_disconnect(Session* session);

			void send_unicast(Session* session, SerializeBuffer* msg);

			unsigned int unique_id();
		}
	}
}