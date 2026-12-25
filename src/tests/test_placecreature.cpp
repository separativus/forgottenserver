#define BOOST_TEST_MODULE placecreature

#include "../otpch.h"

#include "../condition.h"
#include "../game.h"
#include "../movement.h"
#include "../player.h"
#include "../teleport.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Game g_game;
extern MoveEvents* g_moveEvents;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

namespace {

constexpr uint16_t GROUND = 100;
constexpr uint16_t STAIR_DOWN = 101;
constexpr uint16_t STAIR_UP = 102; // to the west
constexpr uint16_t TELEPORTER = 103;

/// A temple tile with nothing around it, a player who logs in and one who may stand in his place.
struct Temple
{
	Temple()
	{
		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}

		auto& types = Item::items.*access(ItemTypes{});
		types.resize(TELEPORTER + 1);
		for (uint16_t id = GROUND; id <= TELEPORTER; ++id) {
			types[id].id = id;
		}
		types[GROUND].group = types[STAIR_DOWN].group = ITEM_GROUP_GROUND;
		types[STAIR_DOWN].floorChange = TILESTATE_FLOORCHANGE_DOWN;
		types[STAIR_UP].floorChange = TILESTATE_FLOORCHANGE_WEST;

		for (Player* p : {&player, &other}) {
			p->setGroup(&group);
			p->incrementReferenceCounter();
		}
	}
	~Temple()
	{
		leave(player);
		leave(other);
	}

	static void lay(const Position& pos, uint16_t groundId = GROUND)
	{
		Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
		tile->internalAddThing(new Item(groundId));
		g_game.map.setTile(pos, tile);
	}
	static void leave(Player& player)
	{
		Tile* tile = player.getTile();
		if (tile && tile->getThingIndex(&player) != -1) {
			g_game.map.getQTNode(tile->getPosition().x, tile->getPosition().y)->removeCreature(&player);
			tile->removeThing(&player, 0);
		}
	}
	void layStairDown(const Position& pos) const
	{
		lay(pos, STAIR_DOWN);
		lay({pos.x, pos.y, static_cast<uint8_t>(pos.z + 1)});
	}
	void occupy() { BOOST_REQUIRE(g_game.map.placeCreature(temple, &other, false, true)); }
	bool login(bool forced = false) { return g_game.map.placeCreature(temple, &player, false, forced); }

	// each temple on a place of its own, the map outlives the test
	static inline uint16_t nextX = 100;
	const uint16_t x = nextX += 10;
	const Position temple{x, 100, 7};
	const Position north{x, 99, 7};
	const Position east{static_cast<uint16_t>(x + 1), 100, 7};
	Group group{};
	Player player{nullptr};
	Player other{nullptr};
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_a_stair_beside_an_occupied_tile_is_no_free_place, Temple)
{
	lay(temple);
	layStairDown(north);
	occupy();
	BOOST_TEST(!login());
}

BOOST_FIXTURE_TEST_CASE(test_nor_is_a_teleporter, Temple)
{
	lay(temple);
	lay(north);
	g_game.map.getTile(north)->internalAddThing(new Teleport(TELEPORTER));
	occupy();
	BOOST_TEST(!login());
}

BOOST_FIXTURE_TEST_CASE(test_the_plain_tile_is_taken_and_never_the_stair, Temple)
{
	lay(temple);
	layStairDown(north);
	lay(east);
	occupy();
	// the neighbours are tried in a random order
	for (int i = 0; i < 40; ++i) {
		BOOST_REQUIRE(login());
		BOOST_TEST(player.getPosition() == east);
		leave(player);
	}
}

// The temple tile of City of TF.COM PL 2 is a stair itself.
BOOST_FIXTURE_TEST_CASE(test_who_logs_in_on_a_stair_stands_beside_it, Temple)
{
	lay(temple);
	g_game.map.getTile(temple)->internalAddThing(new Item(STAIR_UP));
	lay({static_cast<uint16_t>(x - 1), 100, 6});
	lay(east);
	BOOST_REQUIRE(login());
	BOOST_TEST(player.getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_who_logs_in_on_a_teleporter_stands_beside_it, Temple)
{
	lay(temple);
	g_game.map.getTile(temple)->internalAddThing(new Teleport(TELEPORTER));
	lay(east);
	BOOST_REQUIRE(login());
	BOOST_TEST(player.getPosition() == east);
}

// The way out when nothing around the temple is free.
BOOST_FIXTURE_TEST_CASE(test_a_forced_login_still_takes_the_occupied_tile, Temple)
{
	lay(temple);
	layStairDown(north);
	occupy();
	BOOST_REQUIRE(login(true));
	BOOST_TEST(player.getPosition() == temple);
}
