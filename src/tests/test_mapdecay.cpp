#define BOOST_TEST_MODULE mapdecay

#include "../otpch.h"

#include "../combat.h"
#include "../condition.h"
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
constexpr uint16_t ETERNAL_FIRE = 106; // "replaceable" 0

struct World
{
	World()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.clear();
		types.resize(ETERNAL_FIRE + 1);
		for (uint16_t id : {GROUND, FIRE, TRAP, CORPSE, WATER, CHEST, ETERNAL_FIRE}) {
			types[id].id = id;
		}
		types[GROUND].group = types[WATER].group = ITEM_GROUP_GROUND;

		types[FIRE].type = ITEM_TYPE_MAGICFIELD;
		types[FIRE].decayTo = 0;
		types[FIRE].decayTimeMin = types[FIRE].decayTimeMax = 120;
		types[FIRE].combatType = COMBAT_FIREDAMAGE;
		types[FIRE].conditionDamage.reset(new ConditionDamage(CONDITIONID_COMBAT, CONDITION_FIRE));
		types[FIRE].conditionDamage->addDamage(10, 4000, -10);
		types[FIRE].conditionDamage->setInitDamage(-20);
		types[FIRE].conditionDamage->setParam(CONDITION_PARAM_FIELD, 1);

		types[ETERNAL_FIRE].type = ITEM_TYPE_MAGICFIELD;
		types[ETERNAL_FIRE].replaceable = false;

		for (uint16_t id : {TRAP, CORPSE, WATER}) {
			types[id].decayTo = 0;
			types[id].decayTimeMin = types[id].decayTimeMax = 10;
		}
		types[TRAP].mapDecay = true;
		types[CORPSE].moveable = types[CORPSE].pickupable = true;
		types[CHEST].group = ITEM_GROUP_CONTAINER;

		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}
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
	Item* throwField()
	{
		Item* field = Item::CreateItem(FIRE);
		BOOST_REQUIRE(g_game.internalAddItem(tile(), field) == RETURNVALUE_NOERROR);
		g_game.startDecay(field);
		return field;
	}

	Map map;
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

BOOST_FIXTURE_TEST_CASE(test_a_field_that_cannot_be_replaced_still_takes_no_other, World)
{
	Item* drawn = load(ETERNAL_FIRE, true);
	throwField();
	BOOST_TEST(tile()->getItemList()->size() == 1);
	BOOST_TEST(tile()->getTopDownItem() == drawn);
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
