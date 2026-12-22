#define BOOST_TEST_MODULE walkrules

#include "../otpch.h"

#include "../creature.h"

#include <boost/test/unit_test.hpp>

namespace walk = tfs::walk;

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
