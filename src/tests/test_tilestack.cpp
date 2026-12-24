#define BOOST_TEST_MODULE tilestack

#include "../otpch.h"

#include "../condition.h"
#include "../game.h"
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

namespace {

constexpr uint16_t GROUND = 100;
constexpr uint16_t OLDEST = 101; // the items of the pile, each of its own kind
constexpr uint16_t NEWEST = 112;

std::string word(uint16_t value) { return {static_cast<char>(value & 0xFF), static_cast<char>(value >> 8)}; }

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
		types.resize(NEWEST + 1);
		for (uint16_t id = GROUND; id <= NEWEST; ++id) {
			types[id].id = types[id].clientId = id;
		}
		types[GROUND].group = ITEM_GROUP_GROUND;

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
	std::string added(uint16_t id) const { return '\x6A' + place() + word(id); }
	std::string removed(uint8_t stackpos) const { return '\x6C' + place() + static_cast<char>(stackpos); }
	std::string tile(std::initializer_list<uint16_t> ids) const
	{
		std::string packet = '\x69' + place();
		for (uint16_t id : ids) {
			packet += word(id);
		}
		return packet + std::string{'\0', '\xFF'};
	}

	const Position home{100, 100, 7};
	Group group{};
	std::shared_ptr<ProtocolGame> session;
	Player player;
	DynamicTile pile{101, 100, 7};
	std::vector<Item*> items;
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
