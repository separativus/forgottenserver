#define BOOST_TEST_MODULE textlength

#include "../otpch.h"

#include "../condition.h"
#include "../game.h"
#include "../item.h"
#include "../luascript.h"
#include "../player.h"
#include "../tile.h"
#include "../tools.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Game g_game;
extern LuaEnvironment g_luaEnvironment;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

namespace {

constexpr uint16_t LABEL = 1;

std::string umlauts(size_t count)
{
	std::string text;
	for (size_t i = 0; i < count; ++i) {
		text += "\xC3\xBC";
	}
	return text;
}

struct WriteFixture
{
	WriteFixture()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(LABEL + 1);
		types[LABEL].id = LABEL;

		player.setGUID(1);
		player.setName("Bert");
		player.setID();
		player.setParent(&tile);
		g_game.addPlayer(&player);
		label = new Item(LABEL);
		label->incrementReferenceCounter();
		label->setParent(&tile);
	}
	~WriteFixture()
	{
		g_game.removePlayer(&player);
		label->decrementReferenceCounter();
	}

	/// What stands on a label with room for 64 characters after the player wrote text.
	std::string write(const std::string& text)
	{
		uint32_t windowTextId;
		uint16_t maxWriteLen;
		player.setWriteItem(label, 64);
		player.getWriteItem(windowTextId, maxWriteLen);
		g_game.playerWriteItem(player.getID(), windowTextId, text);
		return std::string{label->getText()};
	}

	DynamicTile tile{100, 100, 7};
	Player player{nullptr};
	Item* label;
};

} // namespace

BOOST_AUTO_TEST_CASE(test_length_counts_characters)
{
	BOOST_TEST(utf8Length("") == 0u);
	BOOST_TEST(utf8Length("label") == 5u);
	BOOST_TEST(utf8Length("Gr\xC3\xBC\xC3\x9F" "e") == 5u);
	BOOST_TEST(utf8Length(umlauts(255)) == 255u);
	BOOST_TEST(utf8Length("\xE2\x82\xAC") == 1u); // three bytes
}

BOOST_FIXTURE_TEST_CASE(test_a_label_takes_as_many_umlauts_as_letters, WriteFixture)
{
	BOOST_TEST(write(std::string(64, 'x')) == std::string(64, 'x'));
	BOOST_TEST(write(umlauts(33)) == umlauts(33));
	BOOST_TEST(write(umlauts(64)) == umlauts(64));
}

BOOST_FIXTURE_TEST_CASE(test_a_text_past_the_limit_is_not_written, WriteFixture)
{
	write("before");
	BOOST_TEST(write(std::string(65, 'x')) == "before");
	BOOST_TEST(write(umlauts(65)) == "before");
}

BOOST_FIXTURE_TEST_CASE(test_a_name_takes_as_many_umlauts_as_letters, WriteFixture)
{
	Player other{nullptr};
	other.setGUID(2);
	other.setName(umlauts(25));
	other.setID();
	g_game.addPlayer(&other);

	Player* found = nullptr;
	BOOST_TEST(g_game.getPlayerByNameWildcard(umlauts(25), found) == RETURNVALUE_NOERROR);
	BOOST_TEST(found == &other);
	found = nullptr;
	BOOST_TEST(g_game.getPlayerByNameWildcard(umlauts(20) + "~", found) == RETURNVALUE_NOERROR);
	BOOST_TEST(found == &other);
	BOOST_TEST(g_game.getPlayerByNameWildcard(umlauts(26), found) == RETURNVALUE_PLAYERWITHTHISNAMEISNOTONLINE);

	g_game.removePlayer(&other);
}

BOOST_FIXTURE_TEST_CASE(test_a_text_dialog_is_as_long_as_its_text_in_characters, WriteFixture)
{
	lua_State* L = g_luaEnvironment.getLuaState();
	const auto dialogLength = [&](const std::string& text, int length) {
		tfs::lua::pushUserdata<Player>(L, &player);
		tfs::lua::setMetatable(L, -1, "Player");
		lua_setglobal(L, "reader");
		const auto code = fmt::format("reader:showTextDialog({:d}, '{:s}', true, {:d})", LABEL, text, length);
		BOOST_REQUIRE(luaL_dostring(L, code.c_str()) == 0);
		uint32_t windowTextId;
		uint16_t maxWriteLen;
		player.getWriteItem(windowTextId, maxWriteLen);
		return maxWriteLen;
	};
	BOOST_TEST(dialogLength(umlauts(40), 64) == 64);
	BOOST_TEST(dialogLength(umlauts(64), 64) == 64);
	BOOST_TEST(dialogLength(umlauts(70), 64) == 70);
	BOOST_TEST(dialogLength(std::string(70, 'x'), 64) == 70);
}
