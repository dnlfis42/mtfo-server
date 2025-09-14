#pragma once

#include "object_pool.h"
#include "serialize_buffer.h"

namespace mtfo
{
	namespace server
	{
		inline ObjectPool<SerializeBuffer> msg_pool;
	}
}