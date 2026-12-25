#define BOOST_TEST_MODULE walkrules

#include "../otpch.h"

#include "../condition.h"
#include "../configmanager.h"
#include "../container.h"
#include "../creature.h"
#include "../events.h"
#include "../game.h"
#include "../monster.h"
#include "../monsters.h"
#include "../movement.h"
#include "../npc.h"
#include "../outputmessage.h"
#include "../player.h"
#include "../protocolgame.h"
#include "../teleport.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Events* g_events;
extern Game g_game;
extern MoveEvents* g_moveEvents;

namespace walk = tfs::walk;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

struct LastStep
{
	using type = uint64_t Creature::*;
	friend type access(LastStep);
};
template struct PrivateAccess<LastStep, &Creature::lastStep>;

struct ActionTask
{
	using type = uint32_t Player::*;
	friend type access(ActionTask);
};
template struct PrivateAccess<ActionTask, &Player::actionTaskEvent>;

struct WalkTask
{
	using type = SchedulerTask* Player::*;
	friend type access(WalkTask);
};
template struct PrivateAccess<WalkTask, &Player::walkTask>;

struct IdleTime
{
	using type = int32_t Player::*;
	friend type access(IdleTime);
};
template struct PrivateAccess<IdleTime, &Player::idleTime>;

struct SessionPlayer
{
	using type = Player* ProtocolGame::*;
	friend type access(SessionPlayer);
};
template struct PrivateAccess<SessionPlayer, &ProtocolGame::player>;

namespace {

/// A player at speed 220 on ground 150: a step takes 681 ms, by the modern rules 550 ms.
struct Walker
{
	explicit Walker(bool classic)
	{
		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}
		if (!g_events) {
			g_events = new Events();
		}
		ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, classic);

		auto& types = Item::items.*access(ItemTypes{});
		types.resize(GROUND + 1);
		types[GROUND].id = GROUND;
		types[GROUND].group = ITEM_GROUP_GROUND;
		types[GROUND].speed = 150;
		for (const Position& pos : {start, east, twoEast, southEast, upstairs, upstairsEast}) {
			if (!g_game.map.getTile(pos)) {
				Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
				tile->internalAddThing(new Item(GROUND));
				g_game.map.setTile(pos, tile);
			}
		}

		player.setGroup(&group);
		player.incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(start, &player, false, true));
	}
	~Walker()
	{
		g_game.map.getQTNode(player.getPosition().x, player.getPosition().y)->removeCreature(&player);
		player.getTile()->removeThing(&player, 0);
		ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, true);
	}

	void step(const Position& pos)
	{
		BOOST_REQUIRE(g_game.internalMoveCreature(player, *g_game.map.getTile(pos), FLAG_NOLIMIT) ==
		              RETURNVALUE_NOERROR);
		BOOST_REQUIRE(player.getPosition() == pos);
	}
	void teleport(const Position& pos, bool pushMove = false)
	{
		BOOST_REQUIRE(g_game.internalTeleport(&player, pos, pushMove) == RETURNVALUE_NOERROR);
		BOOST_REQUIRE(player.getPosition() == pos);
	}
	void push(const Position& from, const Position& to, Player& pusher)
	{
		g_game.playerMoveCreature(&pusher, &player, from, g_game.map.getTile(to));
	}
	void standStill() { player.*access(LastStep{}) = OTSYS_TIME() - 10000; }

	static constexpr uint16_t GROUND = 100;
	const Position start{100, 100, 7};
	const Position east{101, 100, 7};
	const Position twoEast{102, 100, 7};
	const Position southEast{101, 101, 7};
	const Position upstairs{100, 101, 6};
	const Position upstairsEast{101, 101, 6};
	Group group{};
	Player player{nullptr};
};

/// Somebody else, who stands south-east of the start. With a session, what he is told can be read from it.
struct Pusher
{
	explicit Pusher(const Position& pos, ProtocolGame_ptr session = nullptr) : player{session}
	{
		if (session) {
			(*session).*access(SessionPlayer{}) = &player;
		}
		player.setGroup(&group);
		player.incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(pos, &player, false, true));
	}
	~Pusher()
	{
		g_game.map.getQTNode(player.getPosition().x, player.getPosition().y)->removeCreature(&player);
		player.getTile()->removeThing(&player, 0);
	}
	Group group{};
	Player player;
};

/// A player the game finds by the id his packets carry, who drags creatures by mouse.
struct Online
{
	Online(Player& player, uint32_t guid) : player{player}
	{
		player.setGUID(guid);
		player.setName(std::to_string(guid));
		player.setID();
		g_game.addPlayer(&player);
	}
	~Online() { g_game.removePlayer(&player); }

	void drag(const Position& from, const Position& to) { g_game.playerMoveThing(player.getID(), from, 0, 0, to, 1); }
	/// The drag has not happened yet: it waits for its time.
	bool waits() const { return player.*access(ActionTask{}) != 0; }
	/// He is on his way to the creature: the drag waits for the end of his walk.
	bool walksThere() const { return player.*access(WalkTask{}) != nullptr; }

	Player& player;
};

/// A stair north of the start, a hole west of it and a teleporter between the two. None of them is in the way of
/// a path, as the open trap 462 is not.
struct Passages
{
	Passages()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(TELEPORTER + 1);
		types[STAIR].floorChange = TILESTATE_FLOORCHANGE_NORTH;
		types[HOLE].group = ITEM_GROUP_GROUND;
		types[HOLE].floorChange = TILESTATE_FLOORCHANGE_DOWN;
		if (g_game.map.getTile(stair)) {
			return;
		}

		for (const Position& pos : {stair, stairTop, hole, holeBottom, teleporter, teleporterEnd}) {
			Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
			tile->internalAddThing(new Item(pos == hole ? HOLE : Walker::GROUND));
			g_game.map.setTile(pos, tile);
		}
		g_game.map.getTile(stair)->internalAddThing(new Item(STAIR));
		auto forcefield = new Teleport(TELEPORTER);
		forcefield->setDestPos(teleporterEnd);
		g_game.map.getTile(teleporter)->internalAddThing(forcefield);
	}

	static constexpr uint16_t STAIR = 101;
	static constexpr uint16_t HOLE = 102;
	static constexpr uint16_t TELEPORTER = 103;
	const Position stair{100, 99, 7};
	const Position stairTop{100, 98, 6};
	const Position hole{99, 100, 7};
	const Position holeBottom{99, 100, 8};
	const Position teleporter{99, 99, 7};
	const Position teleporterEnd{90, 90, 7};
	/// each of them, and where it takes who gets onto it
	const std::array<std::pair<Position, Position>, 3> ways{
	    {{stair, stairTop}, {hole, holeBottom}, {teleporter, teleporterEnd}}};
};

/// A trap north-east of the start that opens under who gets onto it, as 461 does by its script, and south-west of
/// the start a ground that is a teleporter by its type alone and takes nobody anywhere, as the carving 3169.
struct TrapAndCarving
{
	TrapAndCarving()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(CARVING + 1);
		for (uint16_t id : {TRAP, OPEN_TRAP, CARVING}) {
			types[id].id = id;
			types[id].group = ITEM_GROUP_GROUND;
		}
		types[OPEN_TRAP].floorChange = TILESTATE_FLOORCHANGE_DOWN;
		if (Tile* tile = g_game.map.getTile(trap)) {
			g_game.transformItem(tile->getGround(), TRAP); // an earlier test may have left it open
			return;
		}

		for (const Position& pos : {trap, trapBottom, carving}) {
			Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
			if (pos == carving) {
				tile->internalAddThing(new Teleport(CARVING));
			} else {
				tile->internalAddThing(new Item(pos == trap ? TRAP : Walker::GROUND));
			}
			g_game.map.setTile(pos, tile);
		}

		// data/movements/scripts/decay.lua
		auto event = new MoveEvent(nullptr);
		event->setEventType(MOVE_EVENT_STEP_IN);
		event->stepFunction = [](Creature*, Item* item, const Position&) -> uint32_t {
			g_game.transformItem(item, OPEN_TRAP);
			return 1;
		};
		g_moveEvents->addItemId(event, TRAP);
		g_moveEvents->registerLuaEvent(event);
		g_moveEvents->clearItemIdRange(event);
	}

	bool isOpen() const { return g_game.map.getTile(trap)->getGround()->getID() == OPEN_TRAP; }

	static constexpr uint16_t TRAP = 104;
	static constexpr uint16_t OPEN_TRAP = 105;
	static constexpr uint16_t CARVING = 106;
	const Position trap{101, 99, 7};
	const Position trapBottom{101, 99, 8};
	const Position carving{99, 101, 7};
};

/// Something to carry. It lies on the map, or in the bag on a player's back that he has open.
struct Parcel
{
	explicit Parcel(const Position& pos) : Parcel() { g_game.map.getTile(pos)->internalAddThing(item); }
	explicit Parcel(Player& owner) : Parcel()
	{
		Container* bag = Item::CreateItem(BAG)->getContainer();
		static_cast<Cylinder&>(owner).internalAddThing(CONST_SLOT_BACKPACK, bag);
		bag->internalAddThing(item);
		owner.addContainer(0, bag);
	}
	~Parcel() { g_game.internalRemoveItem(item); }

	static constexpr uint16_t PARCEL = 107;
	static constexpr uint16_t BAG = 108;
	/// where the client finds the first slot of the first container he has open
	static constexpr Position inTheBag{0xFFFF, 0x40, 0};
	Item* item;

private:
	Parcel()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(BAG + 1);
		for (uint16_t id : {PARCEL, BAG}) {
			types[id].id = id;
			types[id].moveable = true;
			types[id].pickupable = true;
		}
		types[BAG].group = ITEM_GROUP_CONTAINER;
		item = Item::CreateItem(PARCEL);
	}
};

/// A monster or an NPC on the map.
struct Placed
{
	Placed(Creature* creature, const Position& pos) : creature{creature}
	{
		creature->incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(pos, creature, false, true));
	}
	~Placed()
	{
		g_game.map.getQTNode(creature->getPosition().x, creature->getPosition().y)->removeCreature(creature);
		creature->getTile()->removeThing(creature, 0);
	}
	Creature* creature;
};

struct ClassicWalker : Walker
{
	ClassicWalker() : Walker(true) {}
};

struct ModernWalker : Walker
{
	ModernWalker() : Walker(false) {}
};

} // namespace

BOOST_AUTO_TEST_CASE(test_classic_step_is_ground_speed_over_speed)
{
	const auto& rules = walk::getRules(true);
	// cut to the millisecond, not rounded up to 50 ms
	BOOST_TEST(walk::getStepDuration(rules, 150, 220) == 681);
	BOOST_TEST(walk::getStepDuration(rules, 150, 900) == 166);
	BOOST_TEST(walk::getStepDuration(rules, 100, 1000) == 100);
}

BOOST_AUTO_TEST_CASE(test_classic_step_without_a_speed_to_divide_by)
{
	const auto& rules = walk::getRules(true);
	BOOST_TEST(walk::getStepDuration(rules, 0, 220) == 500);
	BOOST_TEST(walk::getStepDuration(rules, 0, 900) == 500);
	BOOST_TEST(walk::getStepDuration(rules, 150, 0) == 681);
}

BOOST_AUTO_TEST_CASE(test_modern_step_is_logarithmic_in_50_ms_beats)
{
	const auto& rules = walk::getRules(false);
	BOOST_TEST(walk::getStepDuration(rules, 150, 220) == 550);
	BOOST_TEST(walk::getStepDuration(rules, 150, 900) == 200);
	BOOST_TEST(walk::getStepDuration(rules, 0, 220) == 550);
}

BOOST_AUTO_TEST_CASE(test_diagonal_step_cost)
{
	BOOST_TEST(walk::getRules(true).diagonalCost == 2);
	BOOST_TEST(walk::getRules(false).diagonalCost == 3);
}

BOOST_AUTO_TEST_CASE(test_classic_base_speed_stops_at_level_341)
{
	const auto& rules = walk::getRules(true);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1) == 220);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 340) == 898);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 341) == 900);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 342) == 900);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1000) == 900);
	BOOST_TEST(rules.maxSpeed == 1000);
}

BOOST_AUTO_TEST_CASE(test_modern_base_speed_keeps_rising)
{
	const auto& rules = walk::getRules(false);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 342) == 902);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1000) == 2218);
	BOOST_TEST(rules.maxSpeed == 1500);
}

BOOST_FIXTURE_TEST_CASE(test_classic_teleport_after_standing_still_costs_no_time, ClassicWalker)
{
	teleport(upstairs); // never walked since the login
	BOOST_TEST(player.getWalkDelay() == 0);
	standStill();
	teleport(start);
	BOOST_TEST(player.getWalkDelay() <= 0);
	teleport(east, true); // a script that wants it to look like a step
	BOOST_TEST(player.getWalkDelay() <= 0);
}

BOOST_FIXTURE_TEST_CASE(test_classic_step_still_counts_after_a_teleport, ClassicWalker)
{
	step(east);
	BOOST_TEST(player.getWalkDelay() > 600);
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 600);
	BOOST_TEST(player.getWalkDelay() <= 681);

	teleport(start);
	step(southEast); // diagonal: two steps
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 1300);
	BOOST_TEST(player.getWalkDelay() <= 1362);
}

BOOST_FIXTURE_TEST_CASE(test_modern_teleport_holds_the_next_step, ModernWalker)
{
	standStill();
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 450);
	BOOST_TEST(player.getWalkDelay() <= 550);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_costs_the_pushed_no_time, ClassicWalker)
{
	Pusher other{southEast};
	standStill();
	push(start, east, other.player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() <= 0);
	push(east, start, other.player); // and again at once
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_classic_step_cannot_be_pushed_away, ClassicWalker)
{
	Pusher other{southEast};
	step(east);
	push(east, start, other.player); // not pushable before the step is over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_moves_himself_by_mouse_makes_a_step, ClassicWalker)
{
	standStill();
	push(start, east, player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_holds_the_next_step, ModernWalker)
{
	Pusher other{southEast};
	standStill();
	push(start, east, other.player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 450);
	push(east, start, other.player);
	BOOST_TEST(player.getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_happens_at_once_every_time, ClassicWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	other.player.*access(IdleTime{}) = 60000;
	standStill();
	pusher.drag(start, east);
	BOOST_REQUIRE(player.getPosition() == east);
	pusher.drag(east, start);
	BOOST_REQUIRE(player.getPosition() == start);
	pusher.drag(start, east);
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(!pusher.waits());
	BOOST_TEST(other.player.getIdleTime() == 0); // who pushes is not idle
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_does_not_wait_for_the_pusher, ClassicWalker)
{
	Pusher other{southEast};
	other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
	standStill();
	push(start, east, other.player);
	BOOST_TEST(player.getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_at_once_is_still_checked, ClassicWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, southEast); // no room: the pusher stands there
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(!pusher.waits()); // refused at once, not put off
	step(east);
	pusher.drag(east, start); // not pushable before the step is over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(!pusher.waits());
}

BOOST_FIXTURE_TEST_CASE(test_classic_drag_from_a_distance_is_refused_at_once, ClassicWalker)
{
	// two tiles off, and one tile off on another floor
	for (const Position& pos : {twoEast, upstairs}) {
		auto session = std::make_shared<ProtocolGame>(nullptr);
		Pusher other{pos, session};
		Online pusher{other.player, 1};
		standStill();
		pusher.drag(start, east);
		BOOST_TEST(!pusher.walksThere());
		other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
		pusher.drag(start, east);
		BOOST_TEST(!pusher.waits());
		BOOST_TEST(player.getPosition() == start);

		const auto& out = session->getCurrentBuffer();
		BOOST_REQUIRE(out);
		const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		BOOST_TEST(told.find("You are too far away.") != std::string::npos);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_waits_for_his_step_only, ClassicWalker)
{
	Online self{player, 1};
	player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item
	standStill();
	self.drag(start, east);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
	self.drag(east, start); // the step to the east is not over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(self.waits()); // how long is not checked: the player keeps only the id of what waits
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_diagonally_waits_one_step, ClassicWalker)
{
	Online self{player, 1};
	standStill();
	self.drag(start, southEast);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 600);
	BOOST_TEST(player.getWalkDelay() <= 681);
}

// A step by keyboard and a step of a walk the server makes are one and the same move (Creature::onWalk).
BOOST_FIXTURE_TEST_CASE(test_classic_diagonal_step_that_is_walked_still_costs_two, ClassicWalker)
{
	standStill();
	BOOST_REQUIRE(g_game.internalMoveCreature(&player, DIRECTION_SOUTHEAST, FLAG_IGNOREFIELDDAMAGE) ==
	              RETURNVALUE_NOERROR);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 1300);
	BOOST_TEST(player.getWalkDelay() <= 1362);
}

BOOST_FIXTURE_TEST_CASE(test_classic_self_drag_that_fails_changes_no_step, ClassicWalker)
{
	Pusher other{east};
	step(southEast); // diagonal: two steps
	standStill();
	push(southEast, east, player); // no room: somebody stands there
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getEventStepTicks() == 1362); // what the step before cost still counts
}

BOOST_FIXTURE_TEST_CASE(test_modern_player_who_drags_himself_diagonally_waits_a_diagonal_step, ModernWalker)
{
	standStill();
	push(start, southEast, player);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 1550);
	BOOST_TEST(player.getWalkDelay() <= 1650);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_waits_a_second_and_for_the_pusher, ModernWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, east);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(pusher.waits());

	other.player.setNextAction(OTSYS_TIME() + 1000);
	push(start, east, other.player);
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_modern_drag_from_a_distance_walks_there_first, ModernWalker)
{
	Pusher other{twoEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, southEast);
	BOOST_TEST(pusher.walksThere());
	other.player.onWalkComplete(); // he has arrived: the drag waits for its time now

	other.player.setNextAction(OTSYS_TIME() + 1000); // and he does not set out before he may act again
	pusher.drag(start, southEast);
	BOOST_TEST(pusher.waits());
	BOOST_TEST(!pusher.walksThere());
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_drag_from_a_distance_is_refused_at_once, ClassicWalker)
{
	// two tiles off, and one tile off on another floor
	for (const Position& pos : {twoEast, upstairs}) {
		auto session = std::make_shared<ProtocolGame>(nullptr);
		Pusher other{pos, session};
		Online dragger{other.player, 1};
		Parcel parcel{start};
		dragger.drag(start, east);
		BOOST_TEST(!dragger.walksThere());
		other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
		dragger.drag(start, east);
		BOOST_TEST(!dragger.waits());
		BOOST_TEST(parcel.item->getPosition() == start);

		const auto& out = session->getCurrentBuffer();
		BOOST_REQUIRE(out);
		const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		BOOST_TEST(told.find("You are too far away.") != std::string::npos);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_next_to_the_player_is_dragged, ClassicWalker)
{
	Online self{player, 1};
	Parcel parcel{east};
	self.drag(east, twoEast);
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_in_his_backpack_is_dragged, ClassicWalker)
{
	Online self{player, 1};
	Parcel parcel{player};
	self.drag(Parcel::inTheBag, twoEast);
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_modern_item_drag_from_a_distance_walks_there_first, ModernWalker)
{
	Online self{player, 1};
	Parcel parcel{twoEast};
	self.drag(twoEast, east);
	BOOST_TEST(self.walksThere());
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_a_monster_and_an_npc_from_a_distance_at_once, ClassicWalker)
{
	group.access = true;
	Online gamemaster{player, 1};
	player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
	for (Creature* creature : std::initializer_list<Creature*>{new Monster(new MonsterType()), new Npc("Carl")}) {
		// two tiles off, and one tile off on another floor
		for (const auto& [from, to] : {std::pair{twoEast, east}, std::pair{upstairs, upstairsEast}}) {
			Placed placed{creature, from};
			gamemaster.drag(from, to);
			BOOST_TEST(creature->getPosition() == to);
			BOOST_TEST(!gamemaster.walksThere());
			BOOST_TEST(!gamemaster.waits());
			BOOST_TEST(player.getPosition() == start);
		}
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_no_player_from_a_distance, ClassicWalker)
{
	auto session = std::make_shared<ProtocolGame>(nullptr);
	Pusher other{twoEast, session};
	other.group.access = true;
	Online gamemaster{other.player, 1};
	standStill();
	gamemaster.drag(start, east);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(!gamemaster.walksThere());
	BOOST_TEST(!gamemaster.waits());

	const auto& out = session->getCurrentBuffer();
	BOOST_REQUIRE(out);
	const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
	BOOST_TEST(told.find("You are too far away.") != std::string::npos);
}

// A tutor is no staff in this sense: his group has flags of its own and no access.
BOOST_FIXTURE_TEST_CASE(test_classic_tutor_drags_no_monster_from_a_distance, ClassicWalker)
{
	group.flags = PlayerFlag_TalkOrangeHelpChannel | PlayerFlag_CannotBeMuted;
	Online tutor{player, 1};
	Placed placed{new Monster(new MonsterType()), twoEast};
	tutor.drag(twoEast, east);
	BOOST_TEST(placed.creature->getPosition() == twoEast);
	BOOST_TEST(!tutor.walksThere());
	BOOST_TEST(!tutor.waits());
}

// Staff drags a monster or an NPC from afar; an item he drags no more than anybody.
BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_no_item_from_a_distance, ClassicWalker)
{
	group.access = true;
	Online gamemaster{player, 1};
	// two tiles off, and one tile off on another floor
	for (const Position& pos : {twoEast, upstairs}) {
		Parcel parcel{pos};
		gamemaster.drag(pos, east);
		BOOST_TEST(parcel.item->getPosition() == pos);
		BOOST_TEST(!gamemaster.walksThere());
		BOOST_TEST(!gamemaster.waits());
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_nobody_from_a_distance_onto_a_stair_hole_or_teleporter,
                        ClassicWalker)
{
	Passages passages;
	teleport(twoEast);
	group.access = true;
	Online gamemaster{player, 1};
	Placed placed{new Npc("Carl"), start};
	for (const auto& [way, end] : passages.ways) {
		gamemaster.drag(start, way);
		BOOST_TEST(placed.creature->getPosition() == start);
	}
	gamemaster.drag(start, east); // and where it may stand, it goes
	BOOST_TEST(placed.creature->getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_modern_gamemaster_walks_to_the_monster_he_drags_too, ModernWalker)
{
	group.access = true;
	Online gamemaster{player, 1};
	Placed placed{new Monster(new MonsterType()), twoEast};
	gamemaster.drag(twoEast, east);
	BOOST_TEST(gamemaster.walksThere());
	BOOST_TEST(placed.creature->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_ends_on_no_stair_hole_or_teleporter, ClassicWalker)
{
	Passages passages;
	Pusher other{southEast};
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, other.player);
		BOOST_TEST(player.getPosition() == start);
	}
}

// On the map every stair is also in the way of a path, and that has an answer of its own.
BOOST_FIXTURE_TEST_CASE(test_classic_pusher_is_told_it_is_not_possible, ClassicWalker)
{
	Passages passages;
	auto session = std::make_shared<ProtocolGame>(nullptr);
	Pusher other{southEast, session};
	Tile* stair = g_game.map.getTile(passages.stair);
	stair->setFlag(TILESTATE_BLOCKPATH);
	standStill();
	push(start, passages.stair, other.player);
	stair->resetFlag(TILESTATE_BLOCKPATH);
	BOOST_TEST(player.getPosition() == start);

	const auto& out = session->getCurrentBuffer();
	BOOST_REQUIRE(out);
	const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
	BOOST_TEST(told.find("Sorry, not possible.") != std::string::npos);
	BOOST_TEST(told.find("There is not enough room.") == std::string::npos);
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_goes_through, ClassicWalker)
{
	Passages passages;
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, player);
		BOOST_TEST(player.getPosition() == end);
	}
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_goes_through, ModernWalker)
{
	Passages passages;
	Pusher other{southEast};
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, other.player);
		BOOST_TEST(player.getPosition() == end);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_onto_a_trap_ends_on_it, ClassicWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	push(start, world.trap, other.player);
	BOOST_TEST(world.isOpen());
	BOOST_TEST(player.getPosition() == world.trap); // it opened under him and he did not fall
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_onto_a_trap_falls, ClassicWalker)
{
	TrapAndCarving world;
	standStill();
	push(start, world.trap, player);
	BOOST_TEST(player.getPosition() == world.trapBottom);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_onto_a_trap_falls, ModernWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	push(start, world.trap, other.player);
	BOOST_TEST(player.getPosition() == world.trapBottom);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_onto_a_ground_of_type_teleporter_goes_there, ClassicWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	BOOST_REQUIRE(g_game.map.getTile(world.carving)->hasFlag(TILESTATE_TELEPORT));
	push(start, world.carving, other.player);
	BOOST_TEST(player.getPosition() == world.carving);
}
