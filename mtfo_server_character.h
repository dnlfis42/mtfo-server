#pragma once

#include "mtfo_server_config.h"
#include "mtfo_server_session.h"

namespace mtfo
{
	namespace server
	{
		struct Character
		{
			Session* session = nullptr;
			unsigned int id = 0;
			Pos pos{};
			char direction = 0;
			char facing = 0;
			char hp = 0;
			bool is_valid = false;
			SectorPos sector_pos{};
		};
	}
}