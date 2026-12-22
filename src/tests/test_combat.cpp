#define BOOST_TEST_MODULE combat

#include "../otpch.h"

#include "../combat.h"
#include "../events.h"
#include "../movement.h"
#include "../player.h"
#include "../spectators.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Events* g_events;
extern MoveEvents* g_moveEvents;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

struct CombatTileEffects
{
	using type = void (*)(const SpectatorVec&, Creature*, Tile*, const CombatParams&);
	friend type access(CombatTileEffects);
};
template struct PrivateAccess<CombatTileEffects, &Combat::combatTileEffects>;

namespace {

struct FieldRune
{
	FieldRune()
	{
		if (!g_events) {
			g_events = new Events();
		}
		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}
		(Item::items.*access(ItemTypes{})).clear();
		(Item::items.*access(ItemTypes{})).resize(1);
		addItemTypes({GROUND});
	}

	void addItemTypes(std::initializer_list<uint16_t> ids)
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(std::max<size_t>(types.size(), std::max(ids) + 1));
		for (uint16_t id : ids) {
			types[id].id = id;
		}
	}

	// the id of the item the rune leaves on the tile, 0 for none
	uint16_t cast(uint16_t itemId, tileflags_t zone)
	{
		DynamicTile tile(100, 100, 7);
		tile.setGround(new Item(GROUND));
		tile.setFlag(zone);
		CombatParams params;
		params.itemId = itemId;
		access(CombatTileEffects{})({}, &caster, &tile, params);
		const TileItemVector* items = tile.getItemList();
		return items && !items->empty() ? (*items->begin())->getID() : 0;
	}

	static constexpr uint16_t GROUND = 100;
	Player caster{nullptr};
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_without_nopvp_variants_the_normal_wall_is_placed, FieldRune)
{
	// the 7.6 items.otb ends long before 20669
	addItemTypes({ITEM_MAGICWALL, ITEM_WILDGROWTH});
	BOOST_TEST(cast(ITEM_MAGICWALL_PERSISTENT, TILESTATE_NOPVPZONE) == ITEM_MAGICWALL);
	BOOST_TEST(cast(ITEM_WILDGROWTH_PERSISTENT, TILESTATE_NOPVPZONE) == ITEM_WILDGROWTH);
}

BOOST_FIXTURE_TEST_CASE(test_nopvp_variants_are_used_where_they_exist, FieldRune)
{
	addItemTypes({ITEM_MAGICWALL, ITEM_WILDGROWTH, ITEM_MAGICWALL_NOPVP, ITEM_WILDGROWTH_NOPVP});
	BOOST_TEST(cast(ITEM_MAGICWALL, TILESTATE_NOPVPZONE) == ITEM_MAGICWALL_NOPVP);
	BOOST_TEST(cast(ITEM_WILDGROWTH, TILESTATE_NOPVPZONE) == ITEM_WILDGROWTH_NOPVP);
	BOOST_TEST(cast(ITEM_MAGICWALL, TILESTATE_NONE) == ITEM_MAGICWALL);
	BOOST_TEST(cast(ITEM_WILDGROWTH, TILESTATE_NONE) == ITEM_WILDGROWTH);
}

BOOST_FIXTURE_TEST_CASE(test_an_item_that_does_not_exist_is_not_placed, FieldRune)
{
	BOOST_TEST(cast(ITEM_MAGICWALL, TILESTATE_NONE) == 0);
}
