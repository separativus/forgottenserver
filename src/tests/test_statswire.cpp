#define BOOST_TEST_MODULE statswire

#include "../otpch.h"

#include "../outputmessage.h"
#include "../player.h"
#include "../protocolgame.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

using tfs::statswire::EXPERIENCE_LIMIT;
using tfs::statswire::factor;
using tfs::statswire::POOL_LIMIT;

struct SessionPlayer
{
	using type = Player* ProtocolGame::*;
	friend type access(SessionPlayer);
};
template struct PrivateAccess<SessionPlayer, &ProtocolGame::player>;

struct HealthMax
{
	using type = int32_t Creature::*;
	friend type access(HealthMax);
};
template struct PrivateAccess<HealthMax, &Creature::healthMax>;

struct ManaMax
{
	using type = uint32_t Player::*;
	friend type access(ManaMax);
};
template struct PrivateAccess<ManaMax, &Player::manaMax>;

namespace {

struct Fixture
{
	Fixture() : session(std::make_shared<ProtocolGame>(nullptr)), player(session)
	{
		(*session).*access(SessionPlayer{}) = &player;
		player.setGroup(&group);
	}

	/// The notices the client gets with the stats packet of these maximums, one per line.
	std::string notices(int32_t health, uint32_t mana)
	{
		player.*access(HealthMax{}) = health;
		player.*access(ManaMax{}) = mana;
		session->getCurrentBuffer().reset();
		player.sendStats();

		const auto& out = session->getCurrentBuffer();
		const std::string sent{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		const std::string head{'\xB4', static_cast<char>(MESSAGE_EVENT_ADVANCE)};
		std::string lines;
		for (size_t at = sent.find(head); at != std::string::npos; at = sent.find(head, at + 1)) {
			lines += sent.substr(at + 4, static_cast<uint8_t>(sent[at + 2])) + "\n";
		}
		return lines;
	}

	Group group{};
	std::shared_ptr<ProtocolGame> session;
	Player player;
};

} // namespace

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

BOOST_FIXTURE_TEST_CASE(test_the_client_is_told_when_a_pool_outgrows_its_field, Fixture)
{
	BOOST_TEST(notices(1000, 65535) == "");
	BOOST_TEST(notices(1000, 65536) == "Your client cannot count past 65535, so your mana of 65536 is shown as 6553 "
	                                   "(multiply by 10).\n");
	// once, not with every stats packet
	BOOST_TEST(notices(1000, 65600) == "");
	BOOST_TEST(notices(700000, 65600) == "Your client cannot count past 65535, so your health of 700000 is shown as "
	                                     "7000 (multiply by 100).\n");
	BOOST_TEST(notices(1000, 65535) == "Your health is shown in full again.\nYour mana is shown in full again.\n");
}

BOOST_FIXTURE_TEST_CASE(test_a_client_with_wide_stats_is_told_nothing, Fixture)
{
	player.setOperatingSystem(CLIENTOS_OTCLIENT_LINUX);
	BOOST_TEST(notices(700000, 65536) == "");
	BOOST_TEST(notices(1000, 65535) == "");
}
