#define BOOST_TEST_MODULE items

#include "../otpch.h"

#include "../combat.h"
#include "../condition.h"
#include "../container.h"
#include "../events.h"
#include "../game.h"
#include "../groups.h"
#include "../player.h"
#include "../vocation.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>

extern Events* g_events;
extern Game g_game;
extern Vocations g_vocations;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

struct ToDecayItems
{
	using type = std::forward_list<Item*> Game::*;
	friend type access(ToDecayItems);
};
template struct PrivateAccess<ToDecayItems, &Game::toDecayItems>;

namespace {

constexpr uint16_t BAG = 1;
constexpr uint16_t TORCH = 2;
constexpr uint16_t AMULET = 3;
constexpr uint16_t MAP_FIRE = 4;  // stays, like 1492
constexpr uint16_t RUNE_FIRE = 5; // burns down, like 1487

void addFireField(ItemType& type)
{
	type.group = ITEM_GROUP_MAGICFIELD;
	type.type = ITEM_TYPE_MAGICFIELD;
	type.combatType = COMBAT_FIREDAMAGE;

	auto condition = std::make_unique<ConditionDamage>(CONDITIONID_COMBAT, CONDITION_FIRE);
	condition->addDamage(10, 4000, -10);
	condition->setInitDamage(-20);
	condition->setParam(CONDITION_PARAM_FIELD, 1);
	condition->setParam(CONDITION_PARAM_FORCEUPDATE, 1);
	type.conditionDamage = std::move(condition);
}

struct ItemsFixture
{
	ItemsFixture()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(6);
		for (uint16_t id = 1; id < types.size(); ++id) {
			types[id].id = id;
			types[id].pickupable = true;
		}
		types[TORCH].decayTo = 0;
		types[AMULET].decayTo = 0;
		addFireField(types[MAP_FIRE]);
		addFireField(types[RUNE_FIRE]);

		g_events = new Events();
	}
};

size_t queuedForDecay(const Item* item)
{
	const auto& queue = g_game.*access(ToDecayItems{});
	return std::count(queue.begin(), queue.end(), item);
}

struct Burning
{
	Burning()
	{
		std::istringstream vocations{R"(<vocations><vocation id="1" name="Sorcerer" fromvoc="1" /></vocations>)"};
		g_vocations.loadFromXml(vocations, "test");
		player.setGroup(&group);
		player.setVocation(1);
	}

	int32_t stepInto(Item& field)
	{
		const int32_t before = player.getHealth();
		field.getMagicField()->onStepInField(&player);
		return before - player.getHealth();
	}

	Group group{};
	Player player{nullptr};
};

} // namespace

BOOST_GLOBAL_FIXTURE(ItemsFixture);

BOOST_AUTO_TEST_CASE(test_an_item_that_already_runs_down_is_not_queued_twice)
{
	// equipping a new item starts its decay inside internalAddItem
	Container bag(BAG, 8);
	Item* running = Item::CreateItem(TORCH);
	running->setDuration(60000);
	running->setDecaying(DECAYING_TRUE);
	Item* fresh = Item::CreateItem(TORCH);
	fresh->setDuration(60000);

	BOOST_TEST(g_game.internalAddItem(&bag, running, INDEX_WHEREEVER, 0, false) == RETURNVALUE_NOERROR);
	BOOST_TEST(g_game.internalAddItem(&bag, fresh, INDEX_WHEREEVER, 0, false) == RETURNVALUE_NOERROR);

	BOOST_TEST(queuedForDecay(running) == 0u);
	BOOST_TEST(queuedForDecay(fresh) == 1u);
}

BOOST_AUTO_TEST_CASE(test_the_last_charge_removes_an_item_that_decays_to_nothing)
{
	Container bag(BAG, 8);
	Item* amulet = Item::CreateItem(AMULET);
	amulet->setIntAttr(ITEM_ATTRIBUTE_CHARGES, 1);
	BOOST_TEST(g_game.internalAddItem(&bag, amulet, INDEX_WHEREEVER, 0, false) == RETURNVALUE_NOERROR);
	BOOST_TEST(bag.size() == 1u);

	BOOST_TEST(!g_game.transformItem(amulet, AMULET, 0));
	BOOST_TEST(bag.size() == 0u);
}

BOOST_FIXTURE_TEST_CASE(test_every_field_stepped_into_deals_its_first_hit, Burning)
{
	Item* first = Item::CreateItem(MAP_FIRE);
	Item* second = Item::CreateItem(MAP_FIRE);
	Item* rune = Item::CreateItem(RUNE_FIRE);
	rune->setDuration(120000);
	rune->setDecaying(DECAYING_TRUE);

	BOOST_TEST(stepInto(*first) == 20);
	BOOST_TEST(stepInto(*second) == 20);
	BOOST_TEST(stepInto(*rune) == 20);

	// one series, from its beginning
	const Condition* fire = player.getCondition(CONDITION_FIRE);
	BOOST_REQUIRE(fire);
	BOOST_TEST(fire->getTicks() == 40000);
	BOOST_TEST(static_cast<const ConditionDamage*>(fire)->getTotalDamage() == 100);
}

BOOST_FIXTURE_TEST_CASE(test_a_field_that_changes_under_a_creature_is_no_step, Burning)
{
	Item* field = Item::CreateItem(RUNE_FIRE);
	field->setDuration(120000);
	field->setDecaying(DECAYING_TRUE);
	BOOST_TEST(stepInto(*field) == 20);

	// what Item::setID leaves behind when the large fire burns down to the medium one; the decay starts again after
	// the AddItem event
	field->setDecaying(DECAYING_FALSE);
	BOOST_TEST(stepInto(*field) == 10);
}
