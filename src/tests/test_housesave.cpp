#define BOOST_TEST_MODULE housesave

#include "../otpch.h"

#include "../iomapserialize.h"

#include <boost/test/unit_test.hpp>

struct CoutFixture
{
	CoutFixture() : original(std::cout.rdbuf(captured.rdbuf())) {}
	~CoutFixture() { std::cout.rdbuf(original); }

	std::ostringstream captured;
	std::streambuf* original;
};

BOOST_FIXTURE_TEST_CASE(test_failed_save_is_named_once_after_three_tries, CoutFixture)
{
	int calls = 0;
	BOOST_TEST(!IOMapSerialize::saveWithRetries("items of all houses", [&calls]() {
		++calls;
		return false;
	}));
	BOOST_TEST(calls == 3);
	BOOST_TEST(captured.str() == "[Error - House save] SAVE FAILED after 3 tries: items of all houses. "
	                             "The database keeps their previous save.\n");
}

BOOST_FIXTURE_TEST_CASE(test_save_that_works_on_the_last_try_says_nothing, CoutFixture)
{
	int calls = 0;
	BOOST_TEST(IOMapSerialize::saveWithRetries("items of all houses", [&calls]() { return ++calls == 3; }));
	BOOST_TEST(calls == 3);
	BOOST_TEST(captured.str().empty());
}

BOOST_FIXTURE_TEST_CASE(test_save_that_works_is_not_repeated, CoutFixture)
{
	int calls = 0;
	BOOST_TEST(IOMapSerialize::saveWithRetries("items of all houses", [&calls]() { return ++calls == 1; }));
	BOOST_TEST(calls == 1);
	BOOST_TEST(captured.str().empty());
}
