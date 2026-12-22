#define BOOST_TEST_MODULE loginprotection

#include "../otpch.h"

#include "../condition.h"
#include "../player.h"
#include "../tools.h"

#include <boost/test/unit_test.hpp>

namespace {

struct Fixture
{
	Fixture() { player.setGroup(&group); }

	BlockType_t hit(CombatType_t type, int32_t& damage) { return player.blockHit(nullptr, type, damage); }

	Group group{};
	Player player{nullptr};
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_no_protection_without_a_login, Fixture)
{
	int32_t damage = 100;
	BOOST_TEST(!player.isLoginProtected());
	BOOST_TEST(hit(COMBAT_PHYSICALDAMAGE, damage) == BLOCK_NONE);
	BOOST_TEST(damage == 100);
}

BOOST_FIXTURE_TEST_CASE(test_a_login_blocks_every_kind_of_damage, Fixture)
{
	player.startLoginProtection();
	for (CombatType_t type :
	     {COMBAT_PHYSICALDAMAGE, COMBAT_FIREDAMAGE, COMBAT_EARTHDAMAGE, COMBAT_LIFEDRAIN, COMBAT_MANADRAIN}) {
		int32_t damage = 100;
		BOOST_TEST(hit(type, damage) == BLOCK_IMMUNITY);
		BOOST_TEST(damage == 0);
	}
}

BOOST_FIXTURE_TEST_CASE(test_healing_still_works, Fixture)
{
	player.startLoginProtection();
	int32_t healing = 100;
	BOOST_TEST(hit(COMBAT_HEALING, healing) == BLOCK_NONE);
	BOOST_TEST(healing == 100);
}

BOOST_FIXTURE_TEST_CASE(test_the_protected_player_cannot_attack, Fixture)
{
	Player target(nullptr);
	player.startLoginProtection();
	BOOST_TEST(player.hasCondition(CONDITION_PACIFIED));
	BOOST_TEST(!player.setAttackedCreature(&target));
	BOOST_TEST(player.getAttackedCreature() == nullptr);
}

BOOST_FIXTURE_TEST_CASE(test_the_protected_player_cannot_be_targeted, Fixture)
{
	Player attacker(nullptr);
	player.startLoginProtection();
	BOOST_TEST(!attacker.setAttackedCreature(&player));
	BOOST_TEST(attacker.getAttackedCreature() == nullptr);
}

BOOST_FIXTURE_TEST_CASE(test_protection_ends_after_fifteen_seconds, Fixture)
{
	const int64_t before = OTSYS_TIME();
	player.startLoginProtection();
	const int64_t after = OTSYS_TIME();
	BOOST_TEST(player.isLoginProtected(before + 14999));
	BOOST_TEST(!player.isLoginProtected(after + 15000));
}
