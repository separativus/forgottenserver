#define BOOST_TEST_MODULE speedconditions

#include "../otpch.h"

#include "../condition.h"
#include "../configmanager.h"
#include "../player.h"
#include "../tile.h"

#include <boost/test/unit_test.hpp>

namespace {

constexpr int32_t BASE_SPEED = 220;

bool addSpeed(Player& player, ConditionType_t type, int32_t delta)
{
	Condition* condition = Condition::createCondition(CONDITIONID_COMBAT, type, 60000, 0);
	condition->setParam(CONDITION_PARAM_SPEED, delta);
	return player.addCondition(condition);
}

} // namespace

BOOST_AUTO_TEST_CASE(test_haste_and_paralyze_change_the_speed)
{
	Player hasted(nullptr);
	BOOST_TEST(addSpeed(hasted, CONDITION_HASTE, 60));
	BOOST_TEST(hasted.getSpeed() == BASE_SPEED + 60);

	Player slowed(nullptr);
	BOOST_TEST(addSpeed(slowed, CONDITION_PARALYZE, -100));
	BOOST_TEST(slowed.getSpeed() == BASE_SPEED - 100);
}

BOOST_AUTO_TEST_CASE(test_nothing_slows_a_hasted_creature)
{
	Player player(nullptr);
	addSpeed(player, CONDITION_HASTE, 60);

	BOOST_TEST(!addSpeed(player, CONDITION_PARALYZE, -100));
	BOOST_TEST(player.hasCondition(CONDITION_HASTE));
	BOOST_TEST(!player.hasCondition(CONDITION_PARALYZE));
	BOOST_TEST(player.getSpeed() == BASE_SPEED + 60);
}

BOOST_AUTO_TEST_CASE(test_haste_is_not_renewed_before_it_runs_out)
{
	Player player(nullptr);
	addSpeed(player, CONDITION_HASTE, 60);

	BOOST_TEST(!addSpeed(player, CONDITION_HASTE, 90));
	BOOST_TEST(player.getSpeed() == BASE_SPEED + 60);

	player.removeCondition(CONDITION_HASTE);
	BOOST_TEST(player.getSpeed() == BASE_SPEED);
	BOOST_TEST(addSpeed(player, CONDITION_HASTE, 90));
	BOOST_TEST(player.getSpeed() == BASE_SPEED + 90);
}

BOOST_AUTO_TEST_CASE(test_haste_does_not_lift_a_running_slowdown)
{
	Player player(nullptr);
	addSpeed(player, CONDITION_PARALYZE, -100);

	BOOST_TEST(!addSpeed(player, CONDITION_HASTE, 60));
	BOOST_TEST(player.hasCondition(CONDITION_PARALYZE));
	BOOST_TEST(!player.hasCondition(CONDITION_HASTE));
	BOOST_TEST(player.getSpeed() == BASE_SPEED - 100);
}

// Paralyzed to the lowest speed a step can take 15 s. With the classic rules it
// holds back neither the cure nor the use of an item (a healing rune).
BOOST_AUTO_TEST_CASE(test_a_slowed_step_holds_back_nothing_with_the_classic_rules)
{
	for (bool classic : {true, false}) {
		ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, classic);
		StaticTile tile(100, 100, 7);
		Player player(nullptr);
		player.setParent(&tile);
		addSpeed(player, CONDITION_PARALYZE, -100);

		Creature& creature = player;
		creature.Creature::onCreatureMove(&player, &tile, {100, 100, 7}, &tile, {101, 100, 7}, false);
		BOOST_TEST(player.getWalkDelay() > 0);
		Direction dir = DIRECTION_WEST;
		creature.onWalk(dir);
		BOOST_TEST(player.canDoAction() == classic);

		player.removeCondition(CONDITION_PARALYZE);
		BOOST_TEST(player.hasCondition(CONDITION_PARALYZE) == !classic);
	}
}
