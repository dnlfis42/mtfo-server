#pragma once

#include "mtfo_server_character.h"
#include "mtfo_server_config.h"
#include "mtfo_server_session.h"

#include "serialize_buffer.h"

namespace mtfo
{
	namespace server
	{
		namespace world
		{
			int run();
			void stop(const wchar_t* caller, int line);

			int startup();
			int cleanup();

			void control();
			void monitor();

			Character* find(unsigned int id);

			void update(int loop_cnt);
			void update_sector(Character* character, SectorPos cur_pos, SerializeBuffer* msg);

			void create_character(Session* session, SerializeBuffer* msg);
			void delete_character(Session* session, SerializeBuffer* msg);

			void check_damage(Character* character, SerializeBuffer* msg, Pos range, char damage);

			void send_sector(SectorPos pos, SerializeBuffer* msg, Session* exclude);
			void send_around(SectorPos pos, SerializeBuffer* msg, Session* exclude);
		}

#define SERVER_STOP world::stop(__FUNCTIONW__, __LINE__)
	}
}