#define BOOST_TEST_MODULE player

#include "../otpch.h"

#include "../configmanager.h"
#include "../groups.h"
#include "../player.h"
#include "../vocation.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Vocations g_vocations;

struct LostPercent
{
	using type = double (Player::*)() const;
	friend type access(LostPercent);
};
template struct PrivateAccess<LostPercent, &Player::getLostPercent>;

namespace {

double lostPercentWithBlessings(uint8_t count)
{
	// no vocation is promoted from another one, as in the TibiaFun datapack: the engine then counts everyone as
	// promoted and takes 3 points off, so 7 is the old server's 4%
	std::istringstream vocations{R"(<vocations><vocation id="1" name="Sorcerer" fromvoc="1" /></vocations>)"};
	g_vocations.loadFromXml(vocations, "test");

	Group group{};
	Player player(nullptr);
	player.setGroup(&group);
	player.setVocation(1);
	for (uint8_t i = 0; i < count; ++i) {
		player.addBlessing(i);
	}
	return (player.*access(LostPercent{}))();
}

} // namespace

BOOST_AUTO_TEST_CASE(test_four_blessings_protect_from_every_loss)
{
	// whatever the configured percentage is
	for (int32_t percent : {7, 10, 50}) {
		ConfigManager::setNumber(ConfigManager::DEATH_LOSE_PERCENT, percent);
		BOOST_TEST(lostPercentWithBlessings(4) == 0.);
		BOOST_TEST(lostPercentWithBlessings(5) == 0.);
	}
}

BOOST_AUTO_TEST_CASE(test_fewer_than_four_blessings_leave_the_loss_as_it_is)
{
	ConfigManager::setNumber(ConfigManager::DEATH_LOSE_PERCENT, 7);
	for (uint8_t count : {0, 1, 2, 3}) {
		BOOST_TEST(lostPercentWithBlessings(count) == 0.04);
	}
}

BOOST_AUTO_TEST_CASE(test_a_creature_without_a_tile_is_in_no_special_zone)
{
	// Monster:onSpawn runs before the monster is placed
	Player player(nullptr);
	BOOST_TEST(player.getZone() == ZONE_NORMAL);
}

// tf.com.pl game.cpp:285-321: "blessing > 1", damage*9/100 in whole numbers
BOOST_AUTO_TEST_CASE(test_two_blessings_add_nine_percent_to_magic_damage)
{
	Player player(nullptr);
	player.addBlessing(0);
	BOOST_TEST(player.getBlessingDamageBonus(ORIGIN_SPELL, 1000) == 0);

	player.addBlessing(3);
	for (CombatOrigin origin : {ORIGIN_SPELL, ORIGIN_WAND, ORIGIN_CONDITION}) {
		BOOST_TEST(player.getBlessingDamageBonus(origin, 1000) == 90);
		BOOST_TEST(player.getBlessingDamageBonus(origin, 111) == 9);
		BOOST_TEST(player.getBlessingDamageBonus(origin, 11) == 0);
	}
	for (CombatOrigin origin : {ORIGIN_NONE, ORIGIN_MELEE, ORIGIN_RANGED, ORIGIN_REFLECT}) {
		BOOST_TEST(player.getBlessingDamageBonus(origin, 1000) == 0);
	}

	for (uint8_t i = 0; i < 5; ++i) {
		player.addBlessing(i);
	}
	BOOST_TEST(player.getBlessingDamageBonus(ORIGIN_SPELL, 1000) == 90);

	// what a death does
	for (uint8_t i = 0; i < 6; ++i) {
		player.removeBlessing(i);
	}
	BOOST_TEST(player.getBlessingDamageBonus(ORIGIN_SPELL, 1000) == 0);
}
