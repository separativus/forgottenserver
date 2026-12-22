#define BOOST_TEST_MODULE statswire

#include "../otpch.h"

#include "../protocolgame.h"

#include <boost/test/unit_test.hpp>

using tfs::statswire::EXPERIENCE_LIMIT;
using tfs::statswire::factor;
using tfs::statswire::POOL_LIMIT;

BOOST_AUTO_TEST_CASE(test_what_fits_is_not_scaled)
{
	BOOST_TEST(factor(0, EXPERIENCE_LIMIT) == 1u);
	BOOST_TEST(factor(2147483647, EXPERIENCE_LIMIT) == 1u);
	BOOST_TEST(factor(65535, POOL_LIMIT) == 1u);
}

BOOST_AUTO_TEST_CASE(test_one_past_the_limit_is_divided_by_ten)
{
	BOOST_TEST(factor(2147483648, EXPERIENCE_LIMIT) == 10u);
	BOOST_TEST(factor(65536, POOL_LIMIT) == 10u);
}

BOOST_AUTO_TEST_CASE(test_the_factor_is_the_smallest_that_fits)
{
	// 21474836479 / 10 is exactly the limit, one more is not
	BOOST_TEST(factor(21474836479, EXPERIENCE_LIMIT) == 10u);
	BOOST_TEST(factor(21474836480, EXPERIENCE_LIMIT) == 100u);
	// the richest character of the public highscore on 2026-12-22, level 2487
	BOOST_TEST(factor(255915466574, EXPERIENCE_LIMIT) == 1000u);
	BOOST_TEST(factor(143580, POOL_LIMIT) == 10u);
}

BOOST_AUTO_TEST_CASE(test_every_experience_fits)
{
	// needs a factor past 32 bits
	constexpr uint64_t most = std::numeric_limits<uint64_t>::max();
	BOOST_TEST(factor(most, EXPERIENCE_LIMIT) == 10000000000u);
	BOOST_TEST(most / factor(most, EXPERIENCE_LIMIT) <= EXPERIENCE_LIMIT);
}
