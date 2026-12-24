#define BOOST_TEST_MODULE walkrules

#include "../otpch.h"

#include "../condition.h"
#include "../configmanager.h"
#include "../creature.h"
#include "../events.h"
#include "../game.h"
#include "../movement.h"
#include "../player.h"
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

struct IdleTime
{
	using type = int32_t Player::*;
	friend type access(IdleTime);
};
template struct PrivateAccess<IdleTime, &Player::idleTime>;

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
		for (const Position& pos : {start, east, southEast, upstairs}) {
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
	const Position southEast{101, 101, 7};
	const Position upstairs{100, 101, 6};
	Group group{};
	Player player{nullptr};
};

/// Somebody else, who stands south-east of the start.
struct Pusher
{
	explicit Pusher(const Position& pos)
	{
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
	Player player{nullptr};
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

	Player& player;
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

BOOST_FIXTURE_TEST_CASE(test_classic_drag_from_a_distance_still_waits_for_the_pusher, ClassicWalker)
{
	Pusher other{upstairs};
	Online pusher{other.player, 1};
	other.player.setNextAction(OTSYS_TIME() + 1000);
	standStill();
	pusher.drag(start, east);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(pusher.waits());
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
