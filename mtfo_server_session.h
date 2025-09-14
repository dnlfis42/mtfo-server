#pragma once

#include "ring_buffer.h"

#include <WinSock2.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace mtfo
{
	namespace server
	{
		struct Session
		{
			unsigned int id = 0;
			unsigned int is_valid = 0;
			SOCKET sock = INVALID_SOCKET;
			RingBuffer recv_q;
			RingBuffer send_q;
			DWORD last_rcvd_time = 0;
		};
	}
}