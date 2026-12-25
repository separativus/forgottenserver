#define BOOST_TEST_MODULE tilestack

#include "../otpch.h"

#include "../condition.h"
#include "../configmanager.h"
#include "../game.h"
#include "../luascript.h"
#include "../monster.h"
#include "../monsters.h"
#include "../movement.h"
#include "../outputmessage.h"
#include "../player.h"
#include "../protocolgame.h"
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

struct SessionPlayer
{
	using type = Player* ProtocolGame::*;
	friend type access(SessionPlayer);
};
template struct PrivateAccess<SessionPlayer, &ProtocolGame::player>;

struct DescribeCreature
{
	using type = void (ProtocolGame::*)(NetworkMessage&, const Creature*, bool, uint32_t);
	friend type access(DescribeCreature);
};
template struct PrivateAccess<DescribeCreature, &ProtocolGame::AddCreature>;

struct SetGhostMode
{
	using type = int (*)(lua_State*);
	friend type access(SetGhostMode);
};
template struct PrivateAccess<SetGhostMode, &LuaScriptInterface::luaPlayerSetGhostMode>;

namespace {

constexpr uint16_t GROUND = 100;
constexpr uint16_t OLDEST = 101; // the items of the pile, each of its own kind
constexpr uint16_t NEWEST = 112;
constexpr uint16_t BORDER = 113; // always on top, below a pool
constexpr uint16_t POOL = 114;

std::string word(uint16_t value) { return {static_cast<char>(value & 0xFF), static_cast<char>(value >> 8)}; }
/// An item on the wire: a pool names its fluid as well.
std::string thing(uint16_t id) { return word(id) + (id == POOL ? std::string{'\0'} : ""); }

/// A player beside a tile on which a pile grows, and the packets he gets about it. The 7.x client keeps ten things of
/// a tile: one more goes in where it belongs and the last one, the oldest item, falls off.
struct Watcher
{
	Watcher() : session(std::make_shared<ProtocolGame>(nullptr)), player(session)
	{
		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}

		auto& types = Item::items.*access(ItemTypes{});
		types.resize(POOL + 1);
		for (uint16_t id = GROUND; id <= POOL; ++id) {
			types[id].id = types[id].clientId = id;
		}
		types[GROUND].group = ITEM_GROUP_GROUND;
		types[BORDER].alwaysOnTop = types[POOL].alwaysOnTop = true;
		types[BORDER].alwaysOnTopOrder = 1;
		types[POOL].alwaysOnTopOrder = 2;
		types[POOL].group = ITEM_GROUP_SPLASH;

		if (!g_game.map.getTile(home)) {
			Tile* tile = new DynamicTile(home.x, home.y, home.z);
			tile->internalAddThing(Item::CreateItem(GROUND));
			g_game.map.setTile(home, tile);
		}
		(*session).*access(SessionPlayer{}) = &player;
		player.setGroup(&group);
		player.incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(home, &player, false, true));

		pile.internalAddThing(Item::CreateItem(GROUND));
	}
	~Watcher()
	{
		g_game.map.getQTNode(home.x, home.y)->removeCreature(&player);
		player.getTile()->removeThing(&player, 0);
	}

	/// Puts items on the pile, the newest on top.
	void put(int count)
	{
		for (; count > 0; --count) {
			items.push_back(Item::CreateItem(OLDEST + items.size()));
			BOOST_REQUIRE(g_game.internalAddItem(&pile, items.back()) == RETURNVALUE_NOERROR);
		}
	}
	void take(Item* item) { BOOST_REQUIRE(g_game.internalRemoveItem(item) == RETURNVALUE_NOERROR); }

	/// Puts a border or a pool on the pile.
	void lay(uint16_t id)
	{
		BOOST_REQUIRE(g_game.internalAddItem(&pile, Item::CreateItem(id)) == RETURNVALUE_NOERROR);
	}
	/// Puts a creature on the pile, in front of those that stand there.
	void arrive(Creature& creature)
	{
		creature.setID();
		creature.incrementReferenceCounter();
		pile.addThing(&creature);
		player.sendCreatureAppear(&creature, pile.getPosition());
	}
	Monster& arrive()
	{
		auto monster = new Monster(&type);
		arrive(*monster);
		return *monster;
	}
	void hide(Creature& creature)
	{
		BOOST_REQUIRE(
		    creature.addCondition(Condition::createCondition(CONDITIONID_COMBAT, CONDITION_INVISIBLE, 60000, 0)));
	}
	void show(Creature& creature) { creature.removeCondition(CONDITION_INVISIBLE); }

	/// What the client was sent since the last call.
	std::string sent()
	{
		auto& out = session->getCurrentBuffer();
		const std::string bytes =
		    out ? std::string{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()} : "";
		out.reset();
		return bytes;
	}

	/// The packets as the client gets them: one thing more, the thing at a stack position gone, the whole tile.
	std::string place() const { return word(pile.getPosition().x) + word(pile.getPosition().y) + '\x07'; }
	std::string added(uint16_t id) const { return '\x6A' + place() + thing(id); }
	std::string removed(uint8_t stackpos) const { return '\x6C' + place() + static_cast<char>(stackpos); }
	std::string tile(std::initializer_list<uint16_t> ids) const
	{
		std::string things;
		for (uint16_t id : ids) {
			things += thing(id);
		}
		return tile(things);
	}
	std::string tile(const std::string& things) const { return '\x69' + place() + things + std::string{'\0', '\xFF'}; }
	/// A creature on a tile, as one the client knows or in the long form.
	std::string described(const Creature& creature, bool known = true)
	{
		NetworkMessage msg;
		((*session).*access(DescribeCreature{}))(msg, &creature, known, 0);
		return {reinterpret_cast<const char*>(msg.getBuffer()) + NetworkMessage::INITIAL_BUFFER_POSITION,
		        msg.getLength()};
	}
	std::string turned(const Creature& creature, uint8_t stackpos) const
	{
		const uint32_t id = creature.getID();
		return '\x6B' + place() + static_cast<char>(stackpos) + word(0x63) + word(id & 0xFFFF) + word(id >> 16) +
		       static_cast<char>(creature.getDirection());
	}

	const Position home{100, 100, 7};
	Group group{};
	std::shared_ptr<ProtocolGame> session;
	Player player;
	DynamicTile pile{101, 100, 7};
	std::vector<Item*> items;
	MonsterType& type = *new MonsterType();
};

/// A god on the pile who turns his ghost mode on and off, as /ghost does. The watcher is no staff.
struct Ghost
{
	Ghost()
	{
		ConfigManager::setBoolean(ConfigManager::ALLOW_CLONES, true); // or the list of who is online is written
		group.access = true;
		god.setGroup(&group);
		god.setGUID(1);
	}
	~Ghost()
	{
		god.getTile()->removeThing(&god, 0);
		ConfigManager::setBoolean(ConfigManager::ALLOW_CLONES, false);
		lua_close(L);
	}
	void set(bool ghost)
	{
		lua_settop(L, 0);
		tfs::lua::pushUserdata<Player>(L, &god);
		tfs::lua::pushBoolean(L, ghost);
		access(SetGhostMode{})(L);
		BOOST_REQUIRE(god.isInGhostMode() == ghost);
	}
	lua_State* L = luaL_newstate();
	Group group{};
	Player god{nullptr};
};

} // namespace

// The old server did so for an item a player moved. One that appeared (made by a script, a thrown field) it sent as
// the whole tile once the tile held more than eight things; the client keeps the same ten things either way.
BOOST_FIXTURE_TEST_CASE(test_an_item_put_on_ten_things_is_sent_like_any_other, Watcher)
{
	put(9);
	sent();
	put(1);
	BOOST_TEST(sent() == added(110));
}

// The client now holds nine things and cannot know which one fell off before.
BOOST_FIXTURE_TEST_CASE(test_a_thing_taken_from_eleven_sends_the_tile_again, Watcher)
{
	put(10);
	sent();
	take(items.back());
	BOOST_TEST(sent() == removed(1) + tile({GROUND, 109, 108, 107, 106, 105, 104, 103, 102, 101}));
}

BOOST_FIXTURE_TEST_CASE(test_a_thing_past_the_tenth_is_never_named, Watcher)
{
	put(11);
	sent();
	take(items.front());
	BOOST_TEST(sent() == tile({GROUND, 111, 110, 109, 108, 107, 106, 105, 104, 103}));
}

// A corpse that rots under the pile: the client does not hold it. The tile may be sent again, the change may not.
BOOST_FIXTURE_TEST_CASE(test_a_thing_past_the_tenth_changes_unseen, Watcher)
{
	put(11);
	sent();
	BOOST_REQUIRE(g_game.transformItem(items.front(), NEWEST)->getID() == NEWEST);
	const std::string packets = sent();
	BOOST_TEST((packets.empty() || packets == tile({GROUND, 111, 110, 109, 108, 107, 106, 105, 104, 103})));
}

// Taken from ten, the client still holds the nine that are left: the tile may follow the removal, nothing else may.
// Taken from nine, the removal is all that is sent.
BOOST_FIXTURE_TEST_CASE(test_a_thing_taken_from_nine_is_only_removed, Watcher)
{
	put(9);
	sent();
	take(items[8]);
	const std::string packets = sent();
	const std::string again = tile({GROUND, 108, 107, 106, 105, 104, 103, 102, 101});
	BOOST_TEST((packets == removed(1) || packets == removed(1) + again));
	take(items[7]);
	BOOST_TEST(sent() == removed(1));
}

// It stays on its tile, so nothing else sends the tile again: without it the client is left with nine of ten things.
BOOST_FIXTURE_TEST_CASE(test_a_monster_that_hides_on_a_crowded_tile_sends_the_tile_again, Watcher)
{
	put(9);
	Monster& monster = arrive();
	sent();
	hide(monster);
	BOOST_TEST(sent() == removed(1) + tile({GROUND, 109, 108, 107, 106, 105, 104, 103, 102, 101}));
}

BOOST_FIXTURE_TEST_CASE(test_a_monster_that_hides_with_eight_things_left_is_only_removed, Watcher)
{
	put(7);
	Monster& monster = arrive();
	sent();
	hide(monster);
	BOOST_TEST(sent() == removed(1));
}

// Past the tenth thing the client cannot be told to remove it: the tile goes out, once. (The pile is not a tile of the
// map, so here it is sent as an empty one.)
BOOST_FIXTURE_TEST_CASE(test_a_monster_past_the_tenth_hides_with_one_tile, Watcher)
{
	Monster& oldest = arrive();
	for (int i = 0; i < 9; ++i) {
		arrive();
	}
	sent();
	hide(oldest);
	BOOST_TEST(sent() == '\x69' + place() + "\x01\xFF");
}

// The client would put it in front of the newer one, the server keeps it behind.
BOOST_FIXTURE_TEST_CASE(test_a_monster_shown_again_keeps_its_place, Watcher)
{
	Monster& older = arrive();
	Monster& newer = arrive();
	hide(older);
	sent();
	show(older);
	BOOST_TEST(sent() == tile(word(GROUND) + described(newer) + described(older)));

	player.sendCreatureTurn(&newer);
	BOOST_TEST(sent() == turned(newer, 1));
	player.sendCreatureTurn(&older);
	BOOST_TEST(sent() == turned(older, 2));
}

BOOST_FIXTURE_TEST_CASE(test_a_monster_that_arrives_is_sent_alone, Watcher)
{
	arrive();
	sent();
	Monster& monster = arrive();
	BOOST_TEST(sent() == '\x6A' + place() + described(monster, false));
}

// Staff never loses sight of it and is told its outfit.
BOOST_FIXTURE_TEST_CASE(test_a_monster_that_hides_from_staff_is_not_removed, Watcher)
{
	put(9);
	Monster& monster = arrive();
	group.access = true;
	sent();
	hide(monster);
	BOOST_TEST(sent().substr(0, 1) == "\x8E");
	show(monster);
	BOOST_TEST(sent().substr(0, 1) == "\x8E");
}

BOOST_FIXTURE_TEST_CASE(test_a_god_who_goes_ghost_on_a_crowded_tile_sends_the_tile_again, Watcher)
{
	Ghost ghost;
	put(9);
	arrive(ghost.god);
	sent();
	ghost.set(true);
	BOOST_TEST(sent() == removed(1) + tile({GROUND, 109, 108, 107, 106, 105, 104, 103, 102, 101}));
}

BOOST_FIXTURE_TEST_CASE(test_a_god_who_leaves_ghost_mode_keeps_his_place, Watcher)
{
	Ghost ghost;
	arrive(ghost.god);
	Monster& newer = arrive();
	sent();
	ghost.set(true);
	BOOST_TEST(sent() == removed(2));
	ghost.set(false);
	BOOST_TEST(sent() == tile(word(GROUND) + described(newer) + described(ghost.god)) + '\x83' + place() +
	                         static_cast<char>(CONST_ME_TELEPORT));
}

BOOST_FIXTURE_TEST_CASE(test_a_creature_past_the_tenth_is_never_described_by_its_place, Watcher)
{
	Monster& oldest = arrive();
	std::string things;
	for (int i = 0; i < 9; ++i) {
		things = described(arrive()) + things;
	}
	sent();
	g_game.updateKnownCreature(&oldest);
	BOOST_TEST(sent() == tile(word(GROUND) + things));
}

BOOST_FIXTURE_TEST_CASE(test_a_creature_is_described_again_only_to_who_sees_it, Watcher)
{
	put(1);
	Monster& monster = arrive();
	sent();
	g_game.updateKnownCreature(&monster);
	BOOST_TEST(sent() == '\x6B' + place() + '\x01' + described(monster, false));
	hide(monster);
	sent();
	g_game.updateKnownCreature(&monster);
	BOOST_TEST(sent() == "");
}

// OTClient sorts a new pool or border by rules of its own, so it is told the order. The CipSoft client sorts as the
// server does and gets the item alone.
BOOST_FIXTURE_TEST_CASE(test_otclient_is_told_the_order_of_a_pool_and_a_border, Watcher)
{
	player.setOperatingSystem(CLIENTOS_OTCLIENT_WINDOWS);
	lay(BORDER);
	BOOST_TEST(sent() == added(BORDER));
	lay(POOL);
	BOOST_TEST(sent() == tile({GROUND, BORDER, POOL}));
	put(1);
	BOOST_TEST(sent() == added(OLDEST));
}

BOOST_FIXTURE_TEST_CASE(test_otclient_gets_a_pool_on_bare_ground_alone, Watcher)
{
	player.setOperatingSystem(CLIENTOS_OTCLIENT_WINDOWS);
	put(1);
	sent();
	lay(POOL);
	BOOST_TEST(sent() == added(POOL));
}

BOOST_FIXTURE_TEST_CASE(test_the_cipsoft_client_gets_a_pool_on_a_border_alone, Watcher)
{
	lay(BORDER);
	BOOST_TEST(sent() == added(BORDER));
	for (OperatingSystem_t system : {CLIENTOS_NONE, CLIENTOS_LINUX, CLIENTOS_WINDOWS}) {
		player.setOperatingSystem(system);
		lay(POOL);
		BOOST_TEST(sent() == added(POOL));
		take(pile.getTopTopItem());
		BOOST_TEST(sent() == removed(2));
	}
}
