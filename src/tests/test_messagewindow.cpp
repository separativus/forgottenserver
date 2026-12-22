#define BOOST_TEST_MODULE messagewindow

#include "../otpch.h"

#include "../game.h"
#include "../npc.h"
#include "../outputmessage.h"
#include "../player.h"
#include "../protocolgame.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Game g_game;
extern LuaEnvironment g_luaEnvironment;

struct SessionPlayer
{
	using type = Player* ProtocolGame::*;
	friend type access(SessionPlayer);
};
template struct PrivateAccess<SessionPlayer, &ProtocolGame::player>;

struct SessionVersion
{
	using type = uint16_t ProtocolGame::*;
	friend type access(SessionVersion);
};
template struct PrivateAccess<SessionVersion, &ProtocolGame::version>;

struct DeliverPrivateMessage
{
	using type = void (Game::*)(const std::string&, uint32_t, SpeakClasses, const std::string&);
	friend type access(DeliverPrivateMessage);
};
template struct PrivateAccess<DeliverPrivateMessage, &Game::deliverPrivateMessage>;

namespace {

/// The packets as the client gets them: 0xAD + name, 0xAC + channel id + name.
std::string text(const std::string& s)
{
	return std::string{static_cast<char>(s.size() & 0xFF), static_cast<char>(s.size() >> 8)} + s;
}
std::string window(const std::string& name) { return "\xAD" + text(name); }
std::string npcTab()
{
	return std::string{'\xAC', static_cast<char>(CHANNEL_NPC), '\0'} + text(NPC_CHANNEL_NAME);
}

struct Fixture
{
	Fixture() : session(std::make_shared<ProtocolGame>(nullptr)), player(session)
	{
		(*session).*access(SessionPlayer{}) = &player;
		player.setGUID(1);
		player.setID();
	}
	~Fixture() { luaL_dostring(g_luaEnvironment.getLuaState(), "TibiaFun_npcTalk = nil"); }

	/// What the client is sent for one message from sender.
	std::string message(const std::string& sender)
	{
		session->getCurrentBuffer().reset();
		waits = player.openMessageWindow(sender);
		return sent();
	}

	std::string sent()
	{
		const auto& out = session->getCurrentBuffer();
		return out ? std::string{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()} : "";
	}

	void talkTo(const Npc& npc)
	{
		player.setNpcChannel(true);
		const auto code = fmt::format("TibiaFun_npcTalk = {{[{:d}] = {:d}}}", player.getID(), npc.getID());
		BOOST_REQUIRE(luaL_dostring(g_luaEnvironment.getLuaState(), code.c_str()) == 0);
	}

	std::shared_ptr<ProtocolGame> session;
	Player player;
	bool waits = false;
};

struct TalkFixture : Fixture
{
	TalkFixture() : npc("Carl")
	{
		npc.setID();
		g_game.addNpc(&npc);
	}
	~TalkFixture() { g_game.removeNpc(&npc); }

	Npc npc;
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_only_the_first_message_of_a_sender_opens_a_window, Fixture)
{
	BOOST_TEST(message("Anna") == window("Anna"));
	BOOST_TEST(waits);
	BOOST_TEST(message("Anna") == "");
	// not faster than the first one, which may still be on its way
	BOOST_TEST(waits);
	BOOST_TEST(message("Bert") == window("Bert"));
	BOOST_TEST(message("Anna") == "");
}

BOOST_FIXTURE_TEST_CASE(test_a_window_the_player_opened_is_not_opened_again, Fixture)
{
	player.sendOpenPrivateChannel("Anna");
	BOOST_TEST(message("Anna") == "");
}

BOOST_FIXTURE_TEST_CASE(test_a_new_session_starts_without_windows, Fixture)
{
	message("Anna");
	Fixture relogged;
	BOOST_TEST(relogged.message("Anna") == window("Anna"));
}

BOOST_FIXTURE_TEST_CASE(test_a_newer_protocol_opens_its_windows_itself, Fixture)
{
	(*session).*access(SessionVersion{}) = 1500;
	BOOST_TEST(message("Anna") == "");
	BOOST_TEST(!waits);
}

BOOST_FIXTURE_TEST_CASE(test_an_npc_talk_gets_the_focus_back, TalkFixture)
{
	talkTo(npc);
	BOOST_TEST(message("Anna") == window("Anna") + npcTab());
	BOOST_TEST(message("Anna") == "");
	BOOST_TEST(message("Bert") == window("Bert") + npcTab());
}

BOOST_FIXTURE_TEST_CASE(test_no_jump_back_without_a_talk, TalkFixture)
{
	// the tab outlives the conversation
	player.setNpcChannel(true);
	BOOST_TEST(message("Anna") == window("Anna"));

	// an npc that is gone
	talkTo(npc);
	g_game.removeNpc(&npc);
	BOOST_TEST(message("Bert") == window("Bert"));
}

BOOST_FIXTURE_TEST_CASE(test_no_jump_back_to_a_tab_the_player_closed, TalkFixture)
{
	talkTo(npc);
	player.setNpcChannel(false);
	BOOST_TEST(message("Anna") == window("Anna"));
}

BOOST_FIXTURE_TEST_CASE(test_no_jump_back_out_of_the_npcs_reach, TalkFixture)
{
	DynamicTile counter{100, 100, 7}, near{103, 100, 7}, away{104, 100, 7};
	npc.setParent(&counter);
	talkTo(npc);
	player.setParent(&near);
	BOOST_TEST(message("Anna") == window("Anna") + npcTab());
	player.setParent(&away);
	BOOST_TEST(message("Bert") == window("Bert"));
}

BOOST_FIXTURE_TEST_CASE(test_the_text_arrives_when_its_sender_is_gone, Fixture)
{
	player.setName("Bert");
	g_game.addPlayer(&player);
	(*session).*access(SessionVersion{}) = 760;
	// nobody called Anna is in the game
	(g_game.*access(DeliverPrivateMessage{}))("Anna", player.getID(), TALKTYPE_PRIVATE, "bye");
	BOOST_TEST(sent() == "\xAA" + text("Anna") + std::string{static_cast<char>(TALKTYPE_PRIVATE)} + text("bye"));
	g_game.removePlayer(&player);
}
