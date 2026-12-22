#define BOOST_TEST_MODULE fieldburn

#include "../otpch.h"

#include "../combat.h"
#include "../condition.h"
#include "../creatureevent.h"
#include "../events.h"
#include "../game.h"
#include "../groups.h"
#include "../luascript.h"
#include "../monster.h"
#include "../monsters.h"
#include "../player.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern CreatureEvents* g_creatureEvents;
extern Events* g_events;
extern Game g_game;
extern LuaEnvironment g_luaEnvironment;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

struct RandomStepping
{
	using type = bool Monster::*;
	friend type access(RandomStepping);
};
template struct PrivateAccess<RandomStepping, &Monster::randomStepping>;

struct IsIdle
{
	using type = bool Monster::*;
	friend type access(IsIdle);
};
template struct PrivateAccess<IsIdle, &Monster::isIdle>;

namespace {

// The big flame: 20 on stepping in, then 10 x 10. It burns down to the small one: 10, then 10 x 10.
struct Fire
{
	Fire()
	{
		if (!g_events) {
			g_events = new Events();
		}
		auto& types = Item::items.*access(ItemTypes{});
		types.clear();
		types.resize(SMALL + 1);
		addFire(BIG, 20);
		addFire(SMALL, 10);

		player.setGroup(&group);
		type.info.health = type.info.healthMax = 1000;
	}

	void addFire(uint16_t id, int32_t firstHit)
	{
		ItemType& it = (Item::items.*access(ItemTypes{}))[id];
		it.id = id;
		it.group = ITEM_GROUP_MAGICFIELD;
		it.type = ITEM_TYPE_MAGICFIELD;
		it.combatType = COMBAT_FIREDAMAGE;
		it.conditionDamage.reset(new ConditionDamage(CONDITIONID_COMBAT, CONDITION_FIRE));
		it.conditionDamage->addDamage(COUNT, TICKS, -10);
		it.conditionDamage->setInitDamage(-firstHit);
		it.conditionDamage->setParam(CONDITION_PARAM_FIELD, 1);
		it.conditionDamage->setParam(CONDITION_PARAM_FORCEUPDATE, 1);
	}

	// the field lies on the tile the creature stands on
	MagicField* lay(Creature& creature)
	{
		Tile* tile = new DynamicTile(300, 300, 7);
		MagicField* field = new MagicField(BIG);
		tile->internalAddThing(field);
		creature.setParent(tile);
		return field;
	}

	int32_t lostIn(Creature& creature, int32_t milliseconds)
	{
		int32_t before = creature.getHealth();
		for (int32_t i = 0; i < milliseconds; i += EVENT_CREATURE_THINK_INTERVAL) {
			creature.executeConditions(EVENT_CREATURE_THINK_INTERVAL);
		}
		return before - creature.getHealth();
	}

	int32_t lostByStep(Creature& creature, MagicField* field)
	{
		int32_t before = creature.getHealth();
		field->onStepInField(&creature);
		return before - creature.getHealth();
	}

	static constexpr uint16_t BIG = 100;
	static constexpr uint16_t SMALL = 101;
	static constexpr int32_t COUNT = 10;
	static constexpr int32_t TICKS = 4000;
	Group group{};
	Player player{nullptr};
	MonsterType& type = *new MonsterType();
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_a_burn_runs_out_in_the_field_it_came_from, Fire)
{
	MagicField* field = lay(player);
	BOOST_TEST(lostByStep(player, field) == 20);
	BOOST_TEST(lostIn(player, COUNT * TICKS) == COUNT * 10);
	BOOST_TEST(lostIn(player, COUNT * TICKS) == 0);
}

BOOST_FIXTURE_TEST_CASE(test_a_field_that_burns_down_underfoot_starts_nothing, Fire)
{
	MagicField* field = lay(player);
	field->setDuration(120000);
	field->setDecaying(DECAYING_TRUE);
	lostByStep(player, field);
	lostIn(player, 7 * TICKS);

	// Game::transformItem changes the id in place, then the tile's AddItem event runs, then the decay starts again
	field->setID(SMALL);
	field->setDuration(120000);
	field->setDecaying(DECAYING_FALSE);
	BOOST_TEST(lostByStep(player, field) == 0);
	BOOST_TEST(lostIn(player, COUNT * TICKS) == 3 * 10);

	// whoever steps in now is burnt by the new state
	field->setDecaying(DECAYING_TRUE);
	player.changeHealth(100);
	BOOST_TEST(lostByStep(player, field) == 10);
	BOOST_TEST(lostIn(player, COUNT * TICKS) == COUNT * 10);
}

BOOST_FIXTURE_TEST_CASE(test_every_step_deals_the_whole_first_hit_and_starts_the_series_again, Fire)
{
	Monster* monster = new Monster(&type);
	monster->incrementReferenceCounter();
	for (Creature* creature : std::initializer_list<Creature*>{&player, monster}) {
		MagicField* field = lay(*creature);
		BOOST_TEST(lostByStep(*creature, field) == 20);
		BOOST_TEST(lostIn(*creature, 2 * TICKS) == 20);
		BOOST_TEST(lostByStep(*creature, lay(*creature)) == 20);
		BOOST_TEST(lostIn(*creature, TICKS - EVENT_CREATURE_THINK_INTERVAL) == 0);
		creature->changeHealth(100);
		BOOST_TEST(lostIn(*creature, 2 * COUNT * TICKS) == COUNT * 10);
	}
}

// A monster that chases through a wide fire. The end of its burn would take its permission to cross fields and, with
// nobody in its target list at that moment, send it to sleep and wipe its damage map (Monster::onEndCondition).
BOOST_FIXTURE_TEST_CASE(test_a_monster_keeps_chasing_through_the_next_field, Fire)
{
	Monster* monster = new Monster(&type);
	monster->incrementReferenceCounter();
	monster->*access(RandomStepping{}) = true;
	player.setID();

	MagicField* field = lay(*monster);
	lostByStep(*monster, field);
	monster->addDamagePoints(&player, 50);
	BOOST_TEST(monster->isIgnoringFieldDamage());

	// the next step falls where nothing but the burn keeps the monster awake, and no hit sets the permission anew
	monster->*access(RandomStepping{}) = false;
	BOOST_TEST(lostByStep(*monster, lay(*monster)) == 20);

	BOOST_TEST(monster->isIgnoringFieldDamage());
	BOOST_TEST(!(monster->*access(IsIdle{})));
	BOOST_TEST(monster->getDamageRatio(&player) == 1.);
}

// The hit of a step runs onHealthChange, and a script may take the burn away there: the burn must not be touched after
// its hit (seen by the sanitizer build only).
BOOST_FIXTURE_TEST_CASE(test_a_script_may_end_the_burn_during_the_hit_of_a_step, Fire)
{
	g_luaEnvironment.initState();
	LuaScriptInterface scripts("test");
	scripts.initState();
	g_creatureEvents = new CreatureEvents();
	auto event = new CreatureEvent(&scripts);
	event->setName("Extinguish");
	event->setEventType(CREATURE_EVENT_HEALTHCHANGE);
	BOOST_TEST_REQUIRE(luaL_dostring(scripts.getLuaState(), R"(
		return function(creature, attacker, damage, damageType, secondary, secondaryType, origin)
			creature:removeCondition(CONDITION_FIRE)
			return damage, damageType, secondary, secondaryType
		end
	)") == 0);
	BOOST_TEST_REQUIRE(event->loadCallback());
	event->setLoaded(true);
	g_creatureEvents->registerLuaEvent(event);

	lostByStep(player, lay(player));
	BOOST_TEST_REQUIRE(player.registerCreatureEvent("Extinguish"));
	BOOST_TEST(lostByStep(player, lay(player)) == 20);
	BOOST_TEST(!player.getCondition(CONDITION_FIRE));
}
