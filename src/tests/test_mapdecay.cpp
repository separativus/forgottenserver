#define BOOST_TEST_MODULE mapdecay

#include "../otpch.h"

#include "../combat.h"
#include "../condition.h"
#include "../configmanager.h"
#include "../container.h"
#include "../events.h"
#include "../game.h"
#include "../iomap.h"
#include "../monster.h"
#include "../monsters.h"
#include "../movement.h"
#include "../player.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>
#include <fstream>

extern Events* g_events;
extern Game g_game;
extern MoveEvents* g_moveEvents;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

namespace {

constexpr uint16_t GROUND = 100;
constexpr uint16_t FIRE = 101; // burns down to nothing after two minutes
constexpr uint16_t TRAP = 102; // no field, changes after ten seconds, with "mapdecay"
constexpr uint16_t CORPSE = 103; // the same without it
constexpr uint16_t WATER = 104;  // a ground that changes back
constexpr uint16_t CHEST = 105;
constexpr uint16_t ETERNAL_FIRE = 106; // "replaceable" 0: 30 on stepping in, then 10 x 5
constexpr uint16_t POISON = 107;       // burns down like the fire
constexpr uint16_t SMOKE = 108;        // the same, and hurts nobody

struct World
{
	World()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.clear();
		types.resize(SMOKE + 1);
		for (uint16_t id : {GROUND, FIRE, TRAP, CORPSE, WATER, CHEST, ETERNAL_FIRE, POISON, SMOKE}) {
			types[id].id = id;
		}
		types[GROUND].group = types[WATER].group = ITEM_GROUP_GROUND;

		for (uint16_t id : {FIRE, POISON, SMOKE}) {
			types[id].type = ITEM_TYPE_MAGICFIELD;
			types[id].decayTo = 0;
			types[id].decayTimeMin = types[id].decayTimeMax = 120;
		}
		addDamage(FIRE, COMBAT_FIREDAMAGE, CONDITION_FIRE, 20, 10);
		addDamage(POISON, COMBAT_EARTHDAMAGE, CONDITION_POISON, 20, 10);

		types[ETERNAL_FIRE].type = ITEM_TYPE_MAGICFIELD;
		types[ETERNAL_FIRE].replaceable = false;
		addDamage(ETERNAL_FIRE, COMBAT_FIREDAMAGE, CONDITION_FIRE, 30, 5);

		for (uint16_t id : {TRAP, CORPSE, WATER}) {
			types[id].decayTo = 0;
			types[id].decayTimeMin = types[id].decayTimeMax = 10;
		}
		types[TRAP].mapDecay = true;
		types[CORPSE].moveable = types[CORPSE].pickupable = true;
		types[CHEST].group = ITEM_GROUP_CONTAINER;

		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
			// what movements.xml asks for with onStepInField and onAddField
			for (uint16_t id : {FIRE, ETERNAL_FIRE, POISON, SMOKE}) {
				for (MoveEvent_t eventType : {MOVE_EVENT_STEP_IN, MOVE_EVENT_ADD_ITEM}) {
					auto event = new MoveEvent(nullptr);
					event->setEventType(eventType);
					event->stepFunction = MoveEvent::StepInField;
					event->moveFunction = MoveEvent::AddItemField;
					g_moveEvents->addItemId(event, id);
					g_moveEvents->registerLuaEvent(event);
					g_moveEvents->clearItemIdRange(event);
				}
			}
		}
	}

	// the first hit on stepping in, then ten hits, one every four seconds
	static void addDamage(uint16_t id, CombatType_t combatType, ConditionType_t conditionType, int32_t firstHit,
	                      int32_t hit)
	{
		ItemType& it = (Item::items.*access(ItemTypes{}))[id];
		it.combatType = combatType;
		it.conditionDamage.reset(new ConditionDamage(CONDITIONID_COMBAT, conditionType));
		it.conditionDamage->addDamage(10, 4000, -hit);
		it.conditionDamage->setInitDamage(-firstHit);
		it.conditionDamage->setParam(CONDITION_PARAM_FIELD, 1);
	}

	// A map with one tile at 10,10,7 that holds the ground and the item. The item is a node of the tile or, the short
	// form, an attribute of it. A container can hold another item.
	Item* load(uint16_t id, bool asNode, bool houseTile = false, uint16_t groundId = GROUND, uint16_t contentId = 0)
	{
		const char item = static_cast<char>(id);
		const char ground = static_cast<char>(groundId);
		std::string tile = houseTile ? std::string{'\xFE', OTBM_HOUSETILE, 0, 0, 1, 0, 0, 0}
		                             : std::string{'\xFE', OTBM_TILE, 0, 0};
		tile += {OTBM_ATTR_ITEM, ground, 0};
		if (asNode) {
			tile += {'\xFE', OTBM_ITEM, item, 0};
			if (contentId != 0) {
				tile += {'\xFE', OTBM_ITEM, static_cast<char>(contentId), 0, '\xFF'};
			}
			tile += '\xFF';
		} else {
			tile += {OTBM_ATTR_ITEM, item, 0};
		}

		std::string otbm{'O', 'T', 'B', 'M', '\xFE', 0};
		otbm += {1, 0, 0, 0, 20, 0, 20, 0, 1, 0, 0, 0, CLIENT_VERSION_760, 0, 0, 0};
		// the loader wants an attribute in the data node: an empty description
		otbm += {'\xFE', OTBM_MAP_DATA, OTBM_ATTR_DESCRIPTION, 0, 0, '\xFE', OTBM_TILE_AREA, 10, 0, 10, 0, 7};
		otbm += tile + "\xFF\xFF\xFF\xFF";

		const auto path = std::filesystem::temp_directory_path() / fmt::format("test_mapdecay_{:d}.otbm", getpid());
		std::ofstream(path, std::ios::binary) << otbm;
		IOMap loader;
		const bool loaded = loader.loadMap(&map, path);
		std::filesystem::remove(path);
		BOOST_REQUIRE_MESSAGE(loaded, loader.getLastErrorString());

		Item* loadedItem = map.getTile(10, 10, 7)->getTopDownItem();
		BOOST_REQUIRE(loadedItem);
		BOOST_REQUIRE(loadedItem->getID() == id);
		return loadedItem;
	}

	Tile* tile() { return map.getTile(10, 10, 7); }

	// what a spell does with its field
	Item* throwField(uint16_t id = FIRE)
	{
		Item* field = Item::CreateItem(id);
		BOOST_REQUIRE(g_game.internalAddItem(tile(), field) == RETURNVALUE_NOERROR);
		g_game.startDecay(field);
		return field;
	}

	// a monster with 1000 hit points
	static Monster* spawn(MonsterType& type = *new MonsterType())
	{
		if (!g_events) {
			g_events = new Events();
		}
		type.info.health = type.info.healthMax = 1000;
		Monster* monster = new Monster(&type);
		monster->incrementReferenceCounter();
		return monster;
	}

	static int32_t lostIn(Creature& creature, int32_t milliseconds)
	{
		int32_t before = creature.getHealth();
		for (int32_t i = 0; i < milliseconds; i += EVENT_CREATURE_THINK_INTERVAL) {
			creature.executeConditions(EVENT_CREATURE_THINK_INTERVAL);
		}
		return before - creature.getHealth();
	}

	Map map;
};

// classicWalking for the length of a test: the old server's rules or the stock ones.
struct WalkRules
{
	explicit WalkRules(bool classic) { ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, classic); }
	~WalkRules() { ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, false); }
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_a_field_of_the_map_does_not_burn_down, World)
{
	BOOST_TEST(load(FIRE, true)->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_nor_does_one_in_the_short_form, World)
{
	BOOST_TEST(load(FIRE, false)->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_nor_does_one_in_a_house, World)
{
	BOOST_TEST(load(FIRE, true, true)->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_nor_does_a_corpse_of_the_map, World)
{
	BOOST_TEST(load(CORPSE, true)->getDecaying() == DECAYING_FALSE);
	BOOST_TEST(load(CORPSE, false)->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_nor_does_an_item_in_a_container_of_the_map, World)
{
	Container* chest = load(CHEST, true, false, GROUND, CORPSE)->getContainer();
	BOOST_REQUIRE(chest);
	BOOST_REQUIRE(chest->size() == 1);
	BOOST_TEST(chest->getItemByIndex(0)->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_a_type_with_mapdecay_decays_from_the_map_load_on, World)
{
	BOOST_TEST(load(TRAP, true)->getDecaying() == DECAYING_TRUE);
	BOOST_TEST(load(TRAP, false)->getDecaying() == DECAYING_TRUE);
}

BOOST_FIXTURE_TEST_CASE(test_a_ground_of_the_map_changes_back, World)
{
	load(CHEST, true, false, WATER);
	BOOST_TEST(tile()->getGround()->getDecaying() == DECAYING_TRUE);
	load(CHEST, true, true, WATER);
	BOOST_TEST(tile()->getGround()->getDecaying() == DECAYING_TRUE);
}

BOOST_FIXTURE_TEST_CASE(test_a_corpse_of_the_map_stays_when_it_is_moved, World)
{
	Item* drawn = load(CORPSE, true);
	Tile* other = new DynamicTile(11, 10, 7);
	other->internalAddThing(Item::CreateItem(GROUND));
	BOOST_REQUIRE(g_game.internalMoveItem(tile(), other, INDEX_WHEREEVER, drawn, 1, nullptr) == RETURNVALUE_NOERROR);
	BOOST_REQUIRE(other->getTopDownItem() == drawn);
	BOOST_TEST(drawn->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_a_worn_ring_of_the_map_runs_down, World)
{
	Item* drawn = load(CORPSE, true); // like a ring on the map in its worn form: it has a duration and no "mapdecay"
	Group group{};
	Player player{nullptr};
	player.setGroup(&group);
	MoveEvent equip{nullptr};
	BOOST_REQUIRE(MoveEvent::EquipItem(&equip, &player, drawn, CONST_SLOT_RING, true) == RETURNVALUE_NOERROR);
	BOOST_TEST(drawn->getDecaying() == DECAYING_FALSE);
	BOOST_REQUIRE(MoveEvent::EquipItem(&equip, &player, drawn, CONST_SLOT_RING, false) == RETURNVALUE_NOERROR);
	BOOST_TEST(drawn->getDecaying() == DECAYING_TRUE);
}

BOOST_FIXTURE_TEST_CASE(test_a_script_can_start_the_decay_of_an_item_of_the_map, World)
{
	Item* drawn = load(CORPSE, true);
	g_game.startDecay(drawn);
	BOOST_TEST(drawn->getDecaying() == DECAYING_TRUE);
}

BOOST_FIXTURE_TEST_CASE(test_a_corpse_made_in_the_game_decays, World)
{
	load(CHEST, true);
	Item* corpse = Item::CreateItem(CORPSE);
	BOOST_REQUIRE(g_game.internalAddItem(tile(), corpse) == RETURNVALUE_NOERROR);
	BOOST_TEST(corpse->getDecaying() == DECAYING_TRUE);
}

BOOST_FIXTURE_TEST_CASE(test_a_thrown_field_leaves_the_field_of_the_map_under_it, World)
{
	Item* drawn = load(FIRE, true);
	Item* thrown = throwField();
	BOOST_TEST(tile()->getItemList()->size() == 2);
	BOOST_TEST(tile()->getTopDownItem() == thrown);
	BOOST_TEST(tile()->getFieldItem() == thrown);
	BOOST_TEST(thrown->getDecaying() == DECAYING_TRUE);

	Item* second = throwField(); // replaces the first
	BOOST_TEST(thrown->isRemoved());
	BOOST_TEST(tile()->getItemList()->size() == 2);
	BOOST_TEST(tile()->getFieldItem() == second);

	BOOST_REQUIRE(g_game.internalRemoveItem(second) == RETURNVALUE_NOERROR);
	BOOST_TEST(tile()->getItemList()->size() == 1);
	BOOST_TEST(tile()->getFieldItem() == drawn);
	BOOST_TEST(drawn->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_a_thrown_field_lies_on_a_permanent_field_of_the_map, World)
{
	Item* drawn = load(ETERNAL_FIRE, true);
	Item* thrown = throwField();
	BOOST_TEST(tile()->getItemList()->size() == 2);
	BOOST_TEST(tile()->getTopDownItem() == thrown);
	BOOST_TEST(tile()->getFieldItem() == thrown);
	BOOST_TEST(thrown->getDecaying() == DECAYING_TRUE);

	Item* second = throwField(); // replaces the first
	BOOST_TEST(thrown->isRemoved());
	BOOST_TEST(tile()->getItemList()->size() == 2);
	BOOST_TEST(tile()->getTopDownItem() == second);

	BOOST_REQUIRE(g_game.internalRemoveItem(second) == RETURNVALUE_NOERROR);
	BOOST_TEST(tile()->getItemList()->size() == 1);
	BOOST_TEST(tile()->getFieldItem() == drawn);
	BOOST_TEST(drawn->getDecaying() == DECAYING_FALSE);
}

BOOST_FIXTURE_TEST_CASE(test_a_thrown_field_lies_on_a_permanent_field_made_in_the_game, World)
{
	load(CORPSE, true);
	Item* made = throwField(ETERNAL_FIRE);
	Item* thrown = throwField();
	BOOST_TEST(tile()->getItemList()->size() == 3);
	BOOST_TEST(tile()->getTopDownItem() == thrown);
	BOOST_TEST(tile()->getFieldItem() == thrown);
	BOOST_TEST(thrown->getDecaying() == DECAYING_TRUE);

	Item* second = throwField(); // replaces the first
	BOOST_TEST(tile()->getItemList()->size() == 3);
	BOOST_TEST(tile()->getFieldItem() == second);

	BOOST_REQUIRE(g_game.internalRemoveItem(second) == RETURNVALUE_NOERROR);
	BOOST_TEST(tile()->getItemList()->size() == 2);
	BOOST_TEST(tile()->getFieldItem() == made);
}

// The old server hurt by the item ids of the tile, then by its thrown field (tf.com.pl game.cpp:3536-3593).
BOOST_FIXTURE_TEST_CASE(test_a_step_onto_both_is_hurt_by_the_field_of_the_map_and_then_by_the_thrown_one, World)
{
	Monster* monster = spawn();
	load(ETERNAL_FIRE, true);
	throwField();
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(monster->getHealth() == 1000 - 30 - 20);
	// the burn that runs on is the one of the field that hurt last
	BOOST_TEST(lostIn(*monster, 10 * 4000) == 10 * 10);
}

// Only a thrown field waits: two fields of the map hurt in the order they lie, the upper one first.
BOOST_FIXTURE_TEST_CASE(test_a_step_onto_two_fields_of_the_map_is_hurt_by_the_upper_one_first, World)
{
	Monster* monster = spawn();
	load(ETERNAL_FIRE, true);
	Item* upper = Item::CreateItem(FIRE); // as the map loader lays a second item of the tile
	tile()->internalAddThing(upper);
	upper->setLoadedFromMap(true);
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(monster->getHealth() == 1000 - 20 - 30);
	BOOST_TEST(lostIn(*monster, 10 * 4000) == 10 * 5);
}

BOOST_FIXTURE_TEST_CASE(test_a_field_thrown_on_a_permanent_one_made_in_the_game_hurts_after_it, World)
{
	Monster* monster = spawn();
	load(CORPSE, true);
	throwField(ETERNAL_FIRE);
	throwField();
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(monster->getHealth() == 1000 - 30 - 20);
	BOOST_TEST(lostIn(*monster, 10 * 4000) == 10 * 10);
}

// A permanent field is not a thrown one, also if it was made in the game: it does not wait for the one under it.
BOOST_FIXTURE_TEST_CASE(test_a_permanent_field_made_on_a_field_of_the_map_hurts_first, World)
{
	Monster* monster = spawn();
	load(FIRE, true);
	throwField(ETERNAL_FIRE);
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(monster->getHealth() == 1000 - 30 - 20);
	BOOST_TEST(lostIn(*monster, 10 * 4000) == 10 * 10);
}

// With no field of the map under it, the thrown field hurts where it lies: before the script of the item under it.
BOOST_FIXTURE_TEST_CASE(test_a_thrown_field_alone_hurts_once_and_before_what_lies_under_it, World)
{
	static Item* thrown;
	auto event = new MoveEvent(nullptr);
	event->setEventType(MOVE_EVENT_STEP_IN);
	event->stepFunction = [](Creature*, Item*, const Position&) -> uint32_t {
		return g_game.internalRemoveItem(thrown) == RETURNVALUE_NOERROR;
	};
	g_moveEvents->addActionId(event, 1001);
	g_moveEvents->registerLuaEvent(event);
	g_moveEvents->clearActionIdRange(event);

	Monster* monster = spawn();
	load(CORPSE, true)->setActionId(1001);
	thrown = throwField();
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(thrown->isRemoved());
	BOOST_TEST(monster->getHealth() == 1000 - 20);
}

// A script of the tile can take the thrown field away before its turn.
BOOST_FIXTURE_TEST_CASE(test_a_thrown_field_that_is_gone_before_its_turn_hurts_nobody, World)
{
	static Item* thrown;
	auto event = new MoveEvent(nullptr);
	event->setEventType(MOVE_EVENT_STEP_IN);
	event->stepFunction = [](Creature*, Item*, const Position&) -> uint32_t {
		return g_game.internalRemoveItem(thrown) == RETURNVALUE_NOERROR;
	};
	g_moveEvents->addActionId(event, 1000);
	g_moveEvents->registerLuaEvent(event);
	g_moveEvents->clearActionIdRange(event);

	Monster* monster = spawn();
	load(ETERNAL_FIRE, true)->setActionId(1000);
	thrown = throwField();
	monster->setParent(tile());

	g_moveEvents->onCreatureMove(monster, tile(), MOVE_EVENT_STEP_IN);
	BOOST_TEST(thrown->isRemoved());
	BOOST_TEST(monster->getHealth() == 1000);
}

// Nobody steps: the field of the map does not hurt again.
BOOST_FIXTURE_TEST_CASE(test_a_field_thrown_under_a_creature_on_a_permanent_field_hurts_it, World)
{
	Monster* monster = spawn();
	load(ETERNAL_FIRE, true);
	tile()->internalAddThing(monster);
	throwField();
	BOOST_TEST(monster->getHealth() == 1000 - 20);
}

// Each case in a world of its own: a second load would lay its items onto the tile of the first.
BOOST_AUTO_TEST_CASE(test_modern_monster_keeps_off_a_tile_where_one_of_the_fields_hurts_it)
{
	WalkRules modern{false};
	for (uint16_t drawn : {CORPSE, FIRE, ETERNAL_FIRE}) {
		// neither thrown field hurts the monster: it is immune to poison, and smoke hurts nobody
		for (uint16_t thrown : {POISON, SMOKE}) {
			World world;
			MonsterType& type = *new MonsterType();
			type.info.damageImmunities = COMBAT_EARTHDAMAGE;
			type.info.canWalkOnFire = false;
			Monster* monster = World::spawn(type);

			world.load(drawn, true);
			world.throwField(thrown);
			const bool burns = drawn != CORPSE;
			BOOST_TEST(world.tile()->queryAdd(0, *monster, 1, 0) ==
			           (burns ? RETURNVALUE_NOTPOSSIBLE : RETURNVALUE_NOERROR));
			BOOST_TEST(AStarNodes::getTileWalkCost(*monster, world.tile()) == (burns ? MAP_NORMALWALKCOST * 18 : 0));
		}
	}
}

// The old server asked a tile for no field: not for a step, not for a way and not to put a creature there (tf.com.pl
// tile.cpp:18-116, monster.cpp:1407-1412, creature.cpp:290-298), and its path search knew no cost (map.cpp:542-627).
BOOST_AUTO_TEST_CASE(test_classic_monster_is_kept_off_a_tile_by_no_field)
{
	WalkRules classic{true};
	for (uint16_t drawn : {CORPSE, FIRE, ETERNAL_FIRE}) {
		for (uint16_t thrown : {POISON, SMOKE}) {
			World world;
			MonsterType& type = *new MonsterType();
			type.info.damageImmunities = COMBAT_EARTHDAMAGE;
			type.info.canWalkOnFire = false;
			Monster* monster = World::spawn(type);

			world.load(drawn, true);
			world.throwField(thrown);
			// put or pushed there, a step without a way, a step that is taken, a way to a target
			for (uint32_t flags : std::initializer_list<uint32_t>{
			         0, FLAG_PATHFINDING, FLAG_IGNOREFIELDDAMAGE, FLAG_PATHFINDING | FLAG_IGNOREFIELDDAMAGE}) {
				BOOST_TEST(world.tile()->queryAdd(0, *monster, 1, flags) == RETURNVALUE_NOERROR);
			}
			BOOST_TEST(AStarNodes::getTileWalkCost(*monster, world.tile()) == 0);
		}
	}
}

BOOST_FIXTURE_TEST_CASE(test_modern_two_fields_that_hurt_a_monster_cost_its_path_no_more_than_one, World)
{
	WalkRules modern{false};
	MonsterType& type = *new MonsterType();
	type.info.canWalkOnFire = type.info.canWalkOnPoison = false;
	Monster* monster = spawn(type);

	load(ETERNAL_FIRE, true);
	throwField(POISON);
	BOOST_TEST(AStarNodes::getTileWalkCost(*monster, tile()) == MAP_NORMALWALKCOST * 18);
}

BOOST_FIXTURE_TEST_CASE(test_classic_fields_that_hurt_a_monster_cost_its_path_nothing, World)
{
	WalkRules classic{true};
	MonsterType& type = *new MonsterType();
	type.info.canWalkOnFire = type.info.canWalkOnPoison = false;
	Monster* monster = spawn(type);

	load(ETERNAL_FIRE, true);
	throwField(POISON);
	BOOST_TEST(AStarNodes::getTileWalkCost(*monster, tile()) == 0);
}

// What keeps a monster off a tile without a field keeps it off one with a field too.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_is_kept_off_a_tile_with_a_field_by_everything_else, World)
{
	WalkRules classic{true};
	Monster* monster = spawn();
	load(ETERNAL_FIRE, true);
	BOOST_REQUIRE(tile()->queryAdd(0, *monster, 1, FLAG_PATHFINDING) == RETURNVALUE_NOERROR);

	// put there or on a step: a protection zone, a solid thing, fixed or not (it pushes nothing away), a stair, a
	// teleporter
	for (tileflags_t state : {TILESTATE_PROTECTIONZONE, TILESTATE_IMMOVABLEBLOCKSOLID, TILESTATE_BLOCKSOLID,
	                          TILESTATE_FLOORCHANGE_DOWN, TILESTATE_TELEPORT}) {
		tile()->setFlag(state);
		BOOST_TEST(tile()->queryAdd(0, *monster, 1, 0) == RETURNVALUE_NOTPOSSIBLE);
		BOOST_TEST(tile()->queryAdd(0, *monster, 1, FLAG_PATHFINDING) == RETURNVALUE_NOTPOSSIBLE);
		tile()->resetFlag(state);
	}

	// on a step: a thing in the way of a path that is no field, fixed or not
	for (tileflags_t state : {TILESTATE_IMMOVABLENOFIELDBLOCKPATH, TILESTATE_NOFIELDBLOCKPATH}) {
		tile()->setFlag(state);
		BOOST_TEST(tile()->queryAdd(0, *monster, 1, FLAG_PATHFINDING) == RETURNVALUE_NOTPOSSIBLE);
		tile()->resetFlag(state);
	}

	// another creature
	tile()->internalAddThing(spawn());
	BOOST_TEST(tile()->queryAdd(0, *monster, 1, FLAG_PATHFINDING) == RETURNVALUE_NOTENOUGHROOM);
	BOOST_TEST(AStarNodes::getTileWalkCost(*monster, tile()) == MAP_NORMALWALKCOST * 3);
}

BOOST_AUTO_TEST_CASE(test_a_player_is_led_around_a_field_of_the_map_under_a_harmless_one)
{
	for (uint16_t drawn : {CORPSE, FIRE, ETERNAL_FIRE}) {
		World world;
		Group group{};
		Player player{nullptr};
		player.setGroup(&group);

		world.load(drawn, true);
		world.throwField(SMOKE);
		BOOST_TEST(world.tile()->queryAdd(0, player, 1, FLAG_PATHFINDING) ==
		           (drawn != CORPSE ? RETURNVALUE_NOTPOSSIBLE : RETURNVALUE_NOERROR));
	}
}

BOOST_FIXTURE_TEST_CASE(test_without_a_field_the_tile_has_none, World)
{
	load(CORPSE, true);
	Item* thrown = throwField();
	BOOST_TEST(tile()->getFieldItem() == thrown);
	BOOST_REQUIRE(g_game.internalRemoveItem(thrown) == RETURNVALUE_NOERROR);
	BOOST_TEST(!tile()->getFieldItem());
	BOOST_TEST(!tile()->hasFlag(TILESTATE_MAGICFIELD));
}

BOOST_FIXTURE_TEST_CASE(test_a_field_laid_in_the_game_burns_down, World)
{
	Item* thrown = Item::CreateItem(FIRE);
	(new DynamicTile(10, 10, 7))->internalAddThing(thrown);
	g_game.startDecay(thrown);
	BOOST_TEST(thrown->getDecaying() == DECAYING_TRUE);
}

// Its duration never runs, which must not make it look like a field that was laid under the creature this moment.
BOOST_FIXTURE_TEST_CASE(test_every_step_into_a_field_of_the_map_deals_the_whole_first_hit, World)
{
	if (!g_events) {
		g_events = new Events();
	}
	MonsterType& type = *new MonsterType();
	type.info.health = type.info.healthMax = 1000;
	Monster* monster = new Monster(&type);
	monster->incrementReferenceCounter();

	MagicField* field = load(FIRE, true)->getMagicField();
	monster->setParent(map.getTile(10, 10, 7));
	field->onStepInField(monster);
	BOOST_TEST(monster->getHealth() == 980);
	field->onStepInField(monster);
	BOOST_TEST(monster->getHealth() == 960);
}
