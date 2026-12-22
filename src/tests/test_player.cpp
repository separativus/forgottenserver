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
