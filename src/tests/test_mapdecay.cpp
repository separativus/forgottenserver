#define BOOST_TEST_MODULE mapdecay

#include "../otpch.h"

#include "../combat.h"
#include "../condition.h"
#include "../events.h"
#include "../game.h"
#include "../iomap.h"
#include "../monster.h"
#include "../monsters.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>
#include <fstream>

extern Events* g_events;
extern Game g_game;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

namespace {

constexpr uint16_t GROUND = 100;
constexpr uint16_t FIRE = 101; // burns down to nothing after two minutes
constexpr uint16_t TRAP = 102; // no field, changes after ten seconds

struct World
{
	World()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.clear();
		types.resize(TRAP + 1);
		for (uint16_t id : {GROUND, FIRE, TRAP}) {
			types[id].id = id;
		}
		types[GROUND].group = ITEM_GROUP_GROUND;

		types[FIRE].type = ITEM_TYPE_MAGICFIELD;
		types[FIRE].decayTo = 0;
		types[FIRE].decayTimeMin = types[FIRE].decayTimeMax = 120;
		types[FIRE].combatType = COMBAT_FIREDAMAGE;
		types[FIRE].conditionDamage.reset(new ConditionDamage(CONDITIONID_COMBAT, CONDITION_FIRE));
		types[FIRE].conditionDamage->addDamage(10, 4000, -10);
		types[FIRE].conditionDamage->setInitDamage(-20);
		types[FIRE].conditionDamage->setParam(CONDITION_PARAM_FIELD, 1);

		types[TRAP].decayTo = 0;
		types[TRAP].decayTimeMin = types[TRAP].decayTimeMax = 10;
	}

	// A map with one tile at 10,10,7 that holds the ground and the item. The item is a node of the tile or, the short
	// form, an attribute of it.
	Item* load(uint16_t id, bool asNode, bool houseTile = false)
	{
		const char item = static_cast<char>(id);
		const char ground = static_cast<char>(GROUND);
		std::string tile = houseTile ? std::string{'\xFE', OTBM_HOUSETILE, 0, 0, 1, 0, 0, 0}
		                             : std::string{'\xFE', OTBM_TILE, 0, 0};
		tile += {OTBM_ATTR_ITEM, ground, 0};
		if (asNode) {
			tile += {'\xFE', OTBM_ITEM, item, 0, '\xFF'};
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

BOOST_FIXTURE_TEST_CASE(test_other_items_of_the_map_still_decay, World)
{
	BOOST_TEST(load(TRAP, true)->getDecaying() == DECAYING_TRUE);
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
