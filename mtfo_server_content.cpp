#include "mtfo_server_content.h"

#include "mtfo_server_character.h"
#include "mtfo_server_config.h"
#include "mtfo_server_network.h"
#include "mtfo_server_proxy.h"
#include "mtfo_server_session.h"
#include "mtfo_server_world.h"

#include "runtime_profiler.h"
#include "serialize_buffer.h"
#include "simple_logger.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <cmath>

namespace mtfo
{
	namespace server
	{
		Proxy* proxy;

		unsigned int cur_sync_cnt = 0;

		bool Content::init(Proxy* ptr)
		{
			proxy = ptr;

			return true;
		}

		bool Content::cleanup()
		{
			return true;
		}

		bool Content::cs_move_start(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS MOVE START");

			char direction;
			Pos client_pos;

			*msg >> direction >> client_pos.x >> client_pos.y;

			Character* character = world::find(session->id);
			if (character == nullptr)
			{
				network::reserve_disconnect(session);

				return false;
			}

			character->direction = direction;

			switch (direction)
			{
			case DIR_LL:
			case DIR_UL:
			case DIR_DL:
				character->facing = DIR_LL;
				break;
			case DIR_UR:
			case DIR_RR:
			case DIR_DR:
				character->facing = DIR_RR;
				break;
			}

			if (abs(client_pos.x - character->pos.x) >= ERROR_RANGE ||
				abs(client_pos.y - character->pos.y) >= ERROR_RANGE)
			{
				++cur_sync_cnt;

				LOG_ERR(L"MOVESTART", L"sync: server x=%d server y=%d client x=%d client y=%d",
					character->pos.x, character->pos.y, client_pos.x, client_pos.y);

				proxy->mp_sc_sync(msg,
					character->id, character->pos.x, character->pos.y);
				network::send_unicast(session, msg);

				proxy->mp_sc_move_start(msg,
					character->id, character->direction, character->pos.x, character->pos.y);
				world::send_around(character->sector_pos, msg, session);
			}
			else
			{
				character->pos.key = client_pos.key;

				SectorPos cur_sector;
				cur_sector.row = client_pos.y / SECTOR_SIZE;
				cur_sector.col = client_pos.x / SECTOR_SIZE;

				if (cur_sector.key != character->sector_pos.key)
				{
					world::update_sector(character, cur_sector, msg);
				}

				proxy->mp_sc_move_start(msg,
					character->id, character->direction, character->pos.x, character->pos.y);
				world::send_around(cur_sector, msg, session);
			}

			return true;
		}

		bool Content::cs_move_stop(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS MOVE STOP");

			char facing;
			Pos client_pos;

			*msg >> facing >> client_pos.x >> client_pos.y;

			Character* character = world::find(session->id);
			if (character == nullptr)
			{
				network::reserve_disconnect(session);

				return false;
			}

			character->direction = DIR_XX;
			character->facing = facing;

			if (abs(client_pos.x - character->pos.x) >= ERROR_RANGE ||
				abs(client_pos.y - character->pos.y) >= ERROR_RANGE)
			{
				++cur_sync_cnt;

				LOG_ERR(L"MOVESTOP", L"sync: server x=%d server y=%d client x=%d client y=%d",
					character->pos.x, character->pos.y, client_pos.x, client_pos.y);

				proxy->mp_sc_sync(msg, character->id, character->pos.x, character->pos.y);
				network::send_unicast(session, msg);

				proxy->mp_sc_move_stop(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(character->sector_pos, msg, session);
			}
			else
			{
				character->pos.key = client_pos.key;

				SectorPos cur_sector;
				cur_sector.row = client_pos.y / SECTOR_SIZE;
				cur_sector.col = client_pos.x / SECTOR_SIZE;

				if (cur_sector.key != character->sector_pos.key)
				{
					world::update_sector(character, cur_sector, msg);
				}

				proxy->mp_sc_move_stop(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(cur_sector, msg, session);
			}

			return true;
		}

		bool Content::cs_attack_1(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS ATTACK 1");

			char facing;
			Pos client_pos;

			*msg >> facing >> client_pos.x >> client_pos.y;

			Character* character = world::find(session->id);
			if (character == nullptr)
			{
				network::reserve_disconnect(session);

				return false;
			}

			character->facing = facing;

			if (abs(client_pos.x - character->pos.x) >= ERROR_RANGE || 
				abs(client_pos.y - character->pos.y) >= ERROR_RANGE)
			{
				++cur_sync_cnt;

				LOG_ERR(L"ATTACK1", L"sync: server x=%d server y=%d client x=%d client y=%d",
					character->pos.x, character->pos.y, client_pos.x, client_pos.y);

				proxy->mp_sc_sync(msg, character->id, character->pos.x, character->pos.y);
				network::send_unicast(session, msg);

				proxy->mp_sc_attack_1(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(character->sector_pos, msg, session);
			}
			else
			{
				character->pos.key = client_pos.key;

				SectorPos cur_sector;
				cur_sector.row = client_pos.y / SECTOR_SIZE;
				cur_sector.col = client_pos.x / SECTOR_SIZE;

				if (cur_sector.key != character->sector_pos.key)
				{
					world::update_sector(character, cur_sector, msg);
				}

				proxy->mp_sc_attack_1(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(cur_sector, msg, session);
			}

			Pos range;
			range.x = ATTACK_1_RANGE_X;
			range.y = ATTACK_1_RANGE_Y;

			world::check_damage(character, msg, range, ATTACK_1_DAMAGE);

			return true;
		}

		bool Content::cs_attack_2(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS ATTACK 2");

			char facing;
			Pos client_pos;

			*msg >> facing >> client_pos.x >> client_pos.y;

			Character* character = world::find(session->id);
			if (character == nullptr)
			{
				network::reserve_disconnect(session);

				return false;
			}

			character->facing = facing;

			if (abs(client_pos.x - character->pos.x) >= ERROR_RANGE ||
				abs(client_pos.y - character->pos.y) >= ERROR_RANGE)
			{
				++cur_sync_cnt;

				LOG_ERR(L"ATTACK2", L"sync: server x=%d server y=%d client x=%d client y=%d",
					character->pos.x, character->pos.y, client_pos.x, client_pos.y);

				proxy->mp_sc_sync(msg, character->id, character->pos.x, character->pos.y);
				network::send_unicast(session, msg);

				proxy->mp_sc_attack_2(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(character->sector_pos, msg, session);
			}
			else
			{
				character->pos.key = client_pos.key;

				SectorPos cur_sector;
				cur_sector.row = client_pos.y / SECTOR_SIZE;
				cur_sector.col = client_pos.x / SECTOR_SIZE;

				if (cur_sector.key != character->sector_pos.key)
				{
					world::update_sector(character, cur_sector, msg);
				}

				proxy->mp_sc_attack_2(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(cur_sector, msg, session);
			}

			Pos range;
			range.x = ATTACK_2_RANGE_X;
			range.y = ATTACK_2_RANGE_Y;

			world::check_damage(character, msg, range, ATTACK_2_DAMAGE);

			return true;
		}

		bool Content::cs_attack_3(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS ATTACK 3");

			char facing;
			Pos client_pos;

			*msg >> facing >> client_pos.x >> client_pos.y;

			Character* character = world::find(session->id);
			if (character == nullptr)
			{
				network::reserve_disconnect(session);

				return false;
			}

			character->facing = facing;

			if (abs(client_pos.x - character->pos.x) >= ERROR_RANGE || 
				abs(client_pos.y - character->pos.y) >= ERROR_RANGE)
			{
				++cur_sync_cnt;

				LOG_ERR(L"ATTACK3", L"sync: server x=%d server y=%d client x=%d client y=%d",
					character->pos.x, character->pos.y, client_pos.x, client_pos.y);

				proxy->mp_sc_sync(msg, character->id, character->pos.x, character->pos.y);
				network::send_unicast(session, msg);

				proxy->mp_sc_attack_3(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(character->sector_pos, msg, session);
			}
			else
			{
				character->pos.key = client_pos.key;

				SectorPos cur_sector;
				cur_sector.row = client_pos.y / SECTOR_SIZE;
				cur_sector.col = client_pos.x / SECTOR_SIZE;

				if (cur_sector.key != character->sector_pos.key)
				{
					world::update_sector(character, cur_sector, msg);
				}

				proxy->mp_sc_attack_3(msg, character->id, facing, character->pos.x, character->pos.y);
				world::send_around(cur_sector, msg, session);
			}

			Pos range;
			range.x = ATTACK_3_RANGE_X;
			range.y = ATTACK_3_RANGE_Y;

			world::check_damage(character, msg, range, ATTACK_3_DAMAGE);

			return true;
		}

		bool Content::cs_echo(Session* session, SerializeBuffer* msg)
		{
			PROFILE_FUNC(L"CS ECHO");

			DWORD time;

			*msg >> time;

			proxy->mp_sc_echo(msg, time);
			network::send_unicast(session, msg);

			return true;
		}
	}
}