#define BOOST_TEST_MODULE combat

#include "../otpch.h"

#include "../combat.h"
#include "../events.h"
#include "../game.h"
#include "../groups.h"
#include "../luascript.h"
#include "../matrixarea.h"
#include "../monster.h"
#include "../monsters.h"
#include "../movement.h"
#include "../player.h"
#include "../spectators.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Events* g_events;
extern Game g_game;
extern LuaEnvironment g_luaEnvironment;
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

// Two monsters on one tile of the map, and a player who casts at it. Tile and monsters stay with the global g_game.
struct AreaSpell
{
	AreaSpell()
	{
		if (!g_events) {
			g_events = new Events();
		}
		tile = g_game.map.getTile(position);
		if (!tile) {
			tile = new DynamicTile(position.x, position.y, position.z);
			g_game.map.setTile(position, tile);
		}
		while (tile->getCreatureCount() > 0) {
			tile->removeThing(tile->getTopCreature(), 0);
		}

		type.info.health = type.info.healthMax = HEALTH;
		for (Monster*& target : targets) {
			target = new Monster(&type);
			target->setID();
			target->incrementReferenceCounter();
			tile->internalAddThing(target);
			target->setParent(tile);
		}

		caster.setGroup(&group);
		caster.setID();
		caster.setParent(tile);
		combat.setParam(COMBAT_PARAM_TYPE, COMBAT_FIREDAMAGE);
	}

	// the health each of the two loses in one cast
	std::array<int32_t, 2> cast(Creature* creature)
	{
		std::array<int32_t, 2> before{targets[0]->getHealth(), targets[1]->getHealth()};
		combat.doCombat(creature, position);
		return {before[0] - targets[0]->getHealth(), before[1] - targets[1]->getHealth()};
	}

	bool differsInSomeCast(Creature* creature)
	{
		for (int i = 0; i < 100; ++i) {
			auto lost = cast(creature);
			if (lost[0] != lost[1]) {
				return true;
			}
		}
		return false;
	}

	static constexpr int32_t HEALTH = 1000000;
	const Position position{200, 200, 7};
	Tile* tile;
	MonsterType& type = *new MonsterType();
	std::array<Monster*, 2> targets;
	Group group{};
	Player caster{nullptr};
	Combat combat;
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

BOOST_FIXTURE_TEST_CASE(test_each_creature_in_a_wave_takes_a_roll_of_its_own, AreaSpell)
{
	combat.setPlayerCombatValues(COMBAT_FORMULA_DAMAGE, -1000, 0, -1, 0);
	BOOST_TEST(differsInSomeCast(nullptr));
}

BOOST_FIXTURE_TEST_CASE(test_the_critical_bonus_is_rolled_for_each_creature, AreaSpell)
{
	combat.setPlayerCombatValues(COMBAT_FORMULA_DAMAGE, -100, 0, -100, 0);
	BOOST_TEST(!differsInSomeCast(&caster));

	caster.setVarSpecialSkill(SPECIALSKILL_CRITICALHITCHANCE, 50);
	caster.setVarSpecialSkill(SPECIALSKILL_CRITICALHITAMOUNT, 10000);
	BOOST_TEST(differsInSomeCast(&caster));
}

BOOST_FIXTURE_TEST_CASE(test_a_formula_callback_is_asked_once_for_each_creature, AreaSpell)
{
	g_luaEnvironment.initState();
	LuaScriptInterface scripts("test");
	scripts.initState();
	BOOST_TEST_REQUIRE(luaL_dostring(scripts.getLuaState(), R"(
		calls = 0
		function onGetFormulaValues(player, level, magicLevel)
			calls = calls + 1
			return -calls * 10, -calls * 10
		end
	)") == 0);
	combat.setCallback(CALLBACK_PARAM_LEVELMAGICVALUE);
	BOOST_TEST_REQUIRE(combat.getCallback(CALLBACK_PARAM_LEVELMAGICVALUE)->loadCallBack(&scripts, "onGetFormulaValues"));

	auto lost = cast(&caster);
	BOOST_TEST(std::min(lost[0], lost[1]) == 10);
	BOOST_TEST(std::max(lost[0], lost[1]) == 20);
}

BOOST_FIXTURE_TEST_CASE(test_two_blessings_raise_the_damage_of_a_spell_but_not_of_a_blow, AreaSpell)
{
	combat.setPlayerCombatValues(COMBAT_FORMULA_DAMAGE, -1000, 0, -1000, 0);
	caster.addBlessing(0);
	BOOST_TEST(cast(&caster)[0] == 1000);
	caster.addBlessing(1);
	BOOST_TEST(cast(&caster)[0] == 1090);
	BOOST_TEST(cast(nullptr)[0] == 1000);

	combat.setOrigin(ORIGIN_MELEE);
	BOOST_TEST(cast(&caster)[0] == 1000);
}

BOOST_FIXTURE_TEST_CASE(test_two_blessings_raise_the_healing_of_a_spell_but_no_other_healing, AreaSpell)
{
	combat.setPlayerCombatValues(COMBAT_FORMULA_DAMAGE, 1000, 0, 1000, 0);
	combat.setParam(COMBAT_PARAM_TYPE, COMBAT_HEALING);
	combat.setParam(COMBAT_PARAM_AGGRESSIVE, 0);
	for (Monster* target : targets) {
		target->changeHealth(-HEALTH / 2);
	}

	caster.addBlessing(0);
	BOOST_TEST(cast(&caster)[0] == -1000);
	caster.addBlessing(1);
	BOOST_TEST(cast(&caster)[0] == -1090);
	BOOST_TEST(cast(nullptr)[0] == -1000);

	// a potion or a script (Creature.addHealth) has no caster and is no spell
	for (Creature* healer : std::initializer_list<Creature*>{nullptr, &caster}) {
		CombatDamage potion;
		potion.primary.type = COMBAT_HEALING;
		potion.primary.value = 1000;
		int32_t before = targets[0]->getHealth();
		g_game.combatChangeHealth(healer, targets[0], potion);
		BOOST_TEST(targets[0]->getHealth() - before == 1000);
	}

	// a damage spell with its sign turned round still hurts
	combat.setParam(COMBAT_PARAM_TYPE, COMBAT_FIREDAMAGE);
	BOOST_TEST(cast(&caster)[0] == 1090);
}
