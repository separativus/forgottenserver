#define BOOST_TEST_MODULE guild

#include "../otpch.h"

#include "../guild.h"

#include <boost/test/unit_test.hpp>

BOOST_AUTO_TEST_CASE(test_a_rank_is_found_whatever_its_letter_case)
{
	// the names the guild_ranks trigger of schema.sql gives a new guild
	Guild guild(1, "Test");
	guild.addRank(1, "the Leader", 3);
	guild.addRank(2, "a Vice-Leader", 2);

	BOOST_REQUIRE(guild.getRankByName("the leader"));
	BOOST_TEST(guild.getRankByName("the leader")->id == 1u);
	BOOST_TEST(guild.getRankByName("the Leader")->id == 1u);
	BOOST_TEST(guild.getRankByName("A VICE-LEADER")->id == 2u);
	BOOST_TEST(!guild.getRankByName("leader"));
}
