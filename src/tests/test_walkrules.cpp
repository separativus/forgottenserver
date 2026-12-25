#define BOOST_TEST_MODULE walkrules

#include "../otpch.h"

#include "../actions.h"
#include "../combat.h"
#include "../condition.h"
#include "../configmanager.h"
#include "../container.h"
#include "../creature.h"
#include "../events.h"
#include "../game.h"
#include "../monster.h"
#include "../monsters.h"
#include "../movement.h"
#include "../npc.h"
#include "../outputmessage.h"
#include "../player.h"
#include "../protocolgame.h"
#include "../spawn.h"
#include "../spells.h"
#include "../teleport.h"
#include "../tile.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>
#include <filesystem>
#include <fstream>
#include <list>

extern Actions* g_actions;
extern Events* g_events;
extern Game g_game;
extern MoveEvents* g_moveEvents;
extern Spells* g_spells;

namespace walk = tfs::walk;

struct ItemTypes
{
	using type = std::vector<ItemType> Items::*;
	friend type access(ItemTypes);
};
template struct PrivateAccess<ItemTypes, &Items::items>;

struct LastStep
{
	using type = uint64_t Creature::*;
	friend type access(LastStep);
};
template struct PrivateAccess<LastStep, &Creature::lastStep>;

struct ActionTask
{
	using type = uint32_t Player::*;
	friend type access(ActionTask);
};
template struct PrivateAccess<ActionTask, &Player::actionTaskEvent>;

struct WalkTask
{
	using type = SchedulerTask* Player::*;
	friend type access(WalkTask);
};
template struct PrivateAccess<WalkTask, &Player::walkTask>;

struct IdleTime
{
	using type = int32_t Player::*;
	friend type access(IdleTime);
};
template struct PrivateAccess<IdleTime, &Player::idleTime>;

struct SessionPlayer
{
	using type = Player* ProtocolGame::*;
	friend type access(SessionPlayer);
};
template struct PrivateAccess<SessionPlayer, &ProtocolGame::player>;

struct HasFollowPath
{
	using type = bool Creature::*;
	friend type access(HasFollowPath);
};
template struct PrivateAccess<HasFollowPath, &Creature::hasFollowPath>;

struct WalkUpdateTicks
{
	using type = uint32_t Creature::*;
	friend type access(WalkUpdateTicks);
};
template struct PrivateAccess<WalkUpdateTicks, &Creature::walkUpdateTicks>;

struct IsUpdatingPath
{
	using type = bool Creature::*;
	friend type access(IsUpdatingPath);
};
template struct PrivateAccess<IsUpdatingPath, &Creature::isUpdatingPath>;

struct LoadMonster
{
	using type = MonsterType* (Monsters::*)(const std::string&, const std::string&, bool);
	friend type access(LoadMonster);
};
template struct PrivateAccess<LoadMonster, &Monsters::loadMonster>;

namespace {

/// A player at speed 220 on ground 150: a step takes 681 ms, by the modern rules 550 ms.
struct Walker
{
	explicit Walker(bool classic)
	{
		if (!g_moveEvents) {
			g_moveEvents = new MoveEvents();
		}
		if (!g_events) {
			g_events = new Events();
		}
		ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, classic);

		auto& types = Item::items.*access(ItemTypes{});
		types.resize(GROUND + 1);
		types[GROUND].id = GROUND;
		types[GROUND].group = ITEM_GROUP_GROUND;
		types[GROUND].speed = 150;
		for (const Position& pos : {start, east, twoEast, southEast, upstairs, upstairsEast}) {
			if (!g_game.map.getTile(pos)) {
				Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
				tile->internalAddThing(new Item(GROUND));
				g_game.map.setTile(pos, tile);
			}
		}

		player.setGroup(&group);
		player.incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(start, &player, false, true));
	}
	~Walker()
	{
		g_game.map.getQTNode(player.getPosition().x, player.getPosition().y)->removeCreature(&player);
		player.getTile()->removeThing(&player, 0);
		ConfigManager::setBoolean(ConfigManager::CLASSIC_WALKING, true);
	}

	void step(const Position& pos)
	{
		BOOST_REQUIRE(g_game.internalMoveCreature(player, *g_game.map.getTile(pos), FLAG_NOLIMIT) ==
		              RETURNVALUE_NOERROR);
		BOOST_REQUIRE(player.getPosition() == pos);
	}
	void teleport(const Position& pos, bool pushMove = false)
	{
		BOOST_REQUIRE(g_game.internalTeleport(&player, pos, pushMove) == RETURNVALUE_NOERROR);
		BOOST_REQUIRE(player.getPosition() == pos);
	}
	void push(const Position& from, const Position& to, Player& pusher)
	{
		g_game.playerMoveCreature(&pusher, &player, from, g_game.map.getTile(to));
	}
	void standStill() { player.*access(LastStep{}) = OTSYS_TIME() - 10000; }

	static constexpr uint16_t GROUND = 100;
	const Position start{100, 100, 7};
	const Position east{101, 100, 7};
	const Position twoEast{102, 100, 7};
	const Position southEast{101, 101, 7};
	const Position upstairs{100, 101, 6};
	const Position upstairsEast{101, 101, 6};
	Group group{};
	Player player{nullptr};
};

/// Somebody else, who stands south-east of the start. With a session, what he is told can be read from it.
struct Pusher
{
	explicit Pusher(const Position& pos, ProtocolGame_ptr session = nullptr) : player{session}
	{
		if (session) {
			(*session).*access(SessionPlayer{}) = &player;
		}
		player.setGroup(&group);
		player.incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(pos, &player, false, true));
	}
	~Pusher()
	{
		g_game.map.getQTNode(player.getPosition().x, player.getPosition().y)->removeCreature(&player);
		player.getTile()->removeThing(&player, 0);
	}
	Group group{};
	Player player;
};

/// A player the game finds by the id his packets carry, who drags creatures by mouse.
struct Online
{
	Online(Player& player, uint32_t guid) : player{player}
	{
		player.setGUID(guid);
		player.setName(std::to_string(guid));
		player.setID();
		g_game.addPlayer(&player);
	}
	~Online() { g_game.removePlayer(&player); }

	void drag(const Position& from, const Position& to, uint16_t spriteId = 0)
	{
		g_game.playerMoveThing(player.getID(), from, spriteId, 0, to, 1);
	}
	/// What he uses, turns or offers lies on top of its tile, above the ground, or in his bag.
	void use(const Position& pos) { g_game.playerUseItem(player.getID(), pos, stackPos(pos), 0, 0); }
	void useWith(const Position& pos, const Position& target)
	{
		g_game.playerUseItemEx(player.getID(), pos, stackPos(pos), 0, target, 0, 0);
	}
	void useWith(const Position& pos, const Creature& target)
	{
		g_game.playerUseWithCreature(player.getID(), pos, stackPos(pos), target.getID(), 0);
	}
	void rotate(const Position& pos) { g_game.playerRotateItem(player.getID(), pos, stackPos(pos), 0); }
	void offer(const Position& pos, const Player& partner)
	{
		g_game.playerRequestTrade(player.getID(), pos, stackPos(pos), partner.getID(), 0);
	}
	static uint8_t stackPos(const Position& pos) { return pos.x == 0xFFFF ? 0 : 1; }
	/// The drag has not happened yet: it waits for its time.
	bool waits() const { return player.*access(ActionTask{}) != 0; }
	/// He is on his way to the creature: the drag waits for the end of his walk.
	bool walksThere() const { return player.*access(WalkTask{}) != nullptr; }

	Player& player;
};

/// A stair north of the start, a hole west of it and a teleporter between the two. None of them is in the way of
/// a path, as the open trap 462 is not.
struct Passages
{
	Passages()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(TELEPORTER + 1);
		types[STAIR].floorChange = TILESTATE_FLOORCHANGE_NORTH;
		types[HOLE].group = ITEM_GROUP_GROUND;
		types[HOLE].floorChange = TILESTATE_FLOORCHANGE_DOWN;
		if (g_game.map.getTile(stair)) {
			return;
		}

		for (const Position& pos : {stair, stairTop, hole, holeBottom, teleporter, teleporterEnd}) {
			Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
			tile->internalAddThing(new Item(pos == hole ? HOLE : Walker::GROUND));
			g_game.map.setTile(pos, tile);
		}
		g_game.map.getTile(stair)->internalAddThing(new Item(STAIR));
		auto forcefield = new Teleport(TELEPORTER);
		forcefield->setDestPos(teleporterEnd);
		g_game.map.getTile(teleporter)->internalAddThing(forcefield);
	}

	static constexpr uint16_t STAIR = 101;
	static constexpr uint16_t HOLE = 102;
	static constexpr uint16_t TELEPORTER = 103;
	const Position stair{100, 99, 7};
	const Position stairTop{100, 98, 6};
	const Position hole{99, 100, 7};
	const Position holeBottom{99, 100, 8};
	const Position teleporter{99, 99, 7};
	const Position teleporterEnd{90, 90, 7};
	/// each of them, and where it takes who gets onto it
	const std::array<std::pair<Position, Position>, 3> ways{
	    {{stair, stairTop}, {hole, holeBottom}, {teleporter, teleporterEnd}}};
};

/// A trap north-east of the start that opens under who gets onto it, as 461 does by its script, and south-west of
/// the start a ground that is a teleporter by its type alone and takes nobody anywhere, as the carving 3169.
struct TrapAndCarving
{
	TrapAndCarving()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(CARVING + 1);
		for (uint16_t id : {TRAP, OPEN_TRAP, CARVING}) {
			types[id].id = id;
			types[id].group = ITEM_GROUP_GROUND;
		}
		types[OPEN_TRAP].floorChange = TILESTATE_FLOORCHANGE_DOWN;
		if (Tile* tile = g_game.map.getTile(trap)) {
			g_game.transformItem(tile->getGround(), TRAP); // an earlier test may have left it open
			return;
		}

		for (const Position& pos : {trap, trapBottom, carving}) {
			Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
			if (pos == carving) {
				tile->internalAddThing(new Teleport(CARVING));
			} else {
				tile->internalAddThing(new Item(pos == trap ? TRAP : Walker::GROUND));
			}
			g_game.map.setTile(pos, tile);
		}

		// data/movements/scripts/decay.lua
		auto event = new MoveEvent(nullptr);
		event->setEventType(MOVE_EVENT_STEP_IN);
		event->stepFunction = [](Creature*, Item* item, const Position&) -> uint32_t {
			g_game.transformItem(item, OPEN_TRAP);
			return 1;
		};
		g_moveEvents->addItemId(event, TRAP);
		g_moveEvents->registerLuaEvent(event);
		g_moveEvents->clearItemIdRange(event);
	}

	bool isOpen() const { return g_game.map.getTile(trap)->getGround()->getID() == OPEN_TRAP; }

	static constexpr uint16_t TRAP = 104;
	static constexpr uint16_t OPEN_TRAP = 105;
	static constexpr uint16_t CARVING = 106;
	const Position trap{101, 99, 7};
	const Position trapBottom{101, 99, 8};
	const Position carving{99, 101, 7};
};

/// Something to carry. It lies on the map, or in the bag on a player's back that he has open.
struct Parcel
{
	explicit Parcel(const Position& pos) : Parcel() { g_game.map.getTile(pos)->internalAddThing(item); }
	explicit Parcel(Player& owner) : Parcel()
	{
		Container* bag = Item::CreateItem(BAG)->getContainer();
		static_cast<Cylinder&>(owner).internalAddThing(CONST_SLOT_BACKPACK, bag);
		bag->internalAddThing(item);
		owner.addContainer(0, bag);
	}
	~Parcel() { g_game.internalRemoveItem(item); }

	static constexpr uint16_t PARCEL = 107;
	static constexpr uint16_t BAG = 108;
	/// where the client finds the first slot of the first container he has open
	static constexpr Position inTheBag{0xFFFF, 0x40, 0};
	Item* item;

private:
	Parcel()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(std::max<size_t>(types.size(), BAG + 1)); // a wall may stand already
		for (uint16_t id : {PARCEL, BAG}) {
			types[id].id = id;
			types[id].moveable = true;
			types[id].pickupable = true;
		}
		types[BAG].group = ITEM_GROUP_CONTAINER;
		item = Item::CreateItem(PARCEL);
	}
};

/// A monster or an NPC on the map.
struct Placed
{
	Placed(Creature* creature, const Position& pos) : creature{creature}
	{
		creature->incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(pos, creature, false, true));
	}
	~Placed()
	{
		g_game.map.getQTNode(creature->getPosition().x, creature->getPosition().y)->removeCreature(creature);
		creature->getTile()->removeThing(creature, 0);
	}
	Creature* creature;
};

/// A monster in a dead end: the one tile next to it lies east of it and burns, 20 on stepping in. Two tiles north
/// of it, across a gap, stands whom it fights, with one more tile behind him and one on the floor above him. With a
/// way, a tile lies in the gap. As in the datapack, the fire is in the way of a path and the monster's type walks
/// through fire on a way.
struct Lair
{
	explicit Lair(bool way = false) :
	    den(way ? 160 : 150, 150, 7),
	    fire(den.x + 1, 150, 7),
	    gap(den.x, 149, 7),
	    enemy(den.x, 148, 7),
	    behind(den.x, 147, 7),
	    above(den.x, 148, 6)
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(FIRE + 1);
		types[FIRE].id = FIRE;
		types[FIRE].type = ITEM_TYPE_MAGICFIELD;
		types[FIRE].blockPathFind = true;
		types[FIRE].combatType = COMBAT_FIREDAMAGE;
		types[FIRE].conditionDamage.reset(new ConditionDamage(CONDITIONID_COMBAT, CONDITION_FIRE));
		types[FIRE].conditionDamage->addDamage(10, 4000, -10);
		types[FIRE].conditionDamage->setInitDamage(-20);
		types[FIRE].conditionDamage->setParam(CONDITION_PARAM_FIELD, 1);

		if (!g_game.map.getTile(den)) {
			for (const Position& pos : {den, fire, gap, enemy, behind, above}) {
				if (pos == gap && !way) {
					continue;
				}
				Tile* tile = new DynamicTile(pos.x, pos.y, pos.z);
				tile->internalAddThing(new Item(Walker::GROUND));
				g_game.map.setTile(pos, tile);
			}
			g_game.map.getTile(fire)->internalAddThing(new MagicField(FIRE));
		}

		if (!burns) {
			// what movements.xml asks for with onStepInField
			auto event = new MoveEvent(nullptr);
			event->setEventType(MOVE_EVENT_STEP_IN);
			event->stepFunction = MoveEvent::StepInField;
			g_moveEvents->addItemId(event, FIRE);
			g_moveEvents->registerLuaEvent(event);
			g_moveEvents->clearItemIdRange(event);
			burns = true;
		}

		type.info.health = type.info.healthMax = 1000;
		monster = new Monster(&type);
		monster->incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(den, monster, false, true));
		monster->onCreatureAppear(monster, false); // it looks around, as when it is put on the map
		foe.setGroup(&foes);
		foe.incrementReferenceCounter();
		foe.setParent(g_game.map.getTile(enemy));
	}
	~Lair()
	{
		monster->onRemoveCreature(&foe, false);
		g_game.map.getTile(enemy)->resetFlag(TILESTATE_PROTECTIONZONE);
		if (Tile* tile = g_game.map.getTile(gap)) {
			tile->resetFlag(TILESTATE_PROTECTIONZONE);
		}
		g_game.map.getQTNode(monster->getPosition().x, monster->getPosition().y)->removeCreature(monster);
		monster->getTile()->removeThing(monster, 0);
	}

	/// The foe comes into sight: the monster wakes up.
	void meet() { monster->onCreatureAppear(&foe, false); }
	/// It thinks, and then its next step is due.
	void thinkAndWalk()
	{
		monster->onThink(1000);
		monster->onWalk();
	}
	/// Its last step is over.
	void rest() { monster->*access(LastStep{}) = OTSYS_TIME() - 10000; }
	/// Its type hits whom it stands next to, as a Rotworm does and nothing else.
	void addMeleeAttack()
	{
		spellBlock_t& melee = type.info.attackSpells.emplace_back();
		melee.isMelee = true;
		melee.range = 1;
	}
	bool hasItsWay() const { return monster->*access(HasFollowPath{}); }
	/// What it has counted of the two seconds after which the way to the same target is searched again.
	uint32_t sinceItsSearch() const { return monster->*access(WalkUpdateTicks{}); }
	/// The way to its target is still to be searched.
	bool searchIsDue() const { return monster->*access(IsUpdatingPath{}); }

	static constexpr uint16_t FIRE = 109;
	static inline bool burns = false;
	const Position den;
	const Position fire;
	const Position gap;
	const Position enemy;
	const Position behind;
	const Position above;
	MonsterType& type = *new MonsterType();
	Monster* monster;
	Group foes{};
	Player foe{nullptr};
};

/// A melee attack that counts its hits.
struct Hits final : BaseSpell
{
	explicit Hits(Lair& lair) : lair{lair}
	{
		lair.addMeleeAttack();
		lair.type.info.attackSpells.back().spell = this;
	}
	~Hits() { lair.type.info.attackSpells.clear(); }
	bool castSpell(Creature*) override { return false; }
	bool castSpell(Creature*, Creature*) override
	{
		++count;
		return true;
	}

	Lair& lair;
	int count = 0;
};

/// Something on a tile that nobody steps onto or looks past, for as long as it stands there.
struct Wall
{
	explicit Wall(const Position& pos) : tile{*g_game.map.getTile(pos)}
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(WALL + 1);
		types[WALL].id = WALL;
		types[WALL].blockSolid = true;
		types[WALL].blockProjectile = true;
		item = new Item(WALL);
		tile.addThing(item); // who stands near learns of it
	}
	~Wall() { tile.removeThing(item, 1); }

	static constexpr uint16_t WALL = 110;
	Tile& tile;
	Item* item;
};

/// Ground where the map has none, for as long as it lies there.
struct Ground
{
	explicit Ground(const Position& pos)
	{
		if (!g_game.map.getTile(pos)) {
			g_game.map.setTile(pos, new DynamicTile(pos.x, pos.y, pos.z));
		}
		tile = g_game.map.getTile(pos);
		tile->addThing(item); // who stands near learns of it
	}
	~Ground() { tile->removeThing(item, 1); }

	Tile* tile;
	Item* item = new Item(Walker::GROUND);
};

/// A monster the game finds by its id.
struct Target : Placed
{
	explicit Target(const Position& pos) : Placed{new Monster(new MonsterType()), pos}
	{
		creature->setID();
		g_game.addMonster(creature->getMonster());
	}
	~Target() { g_game.removeMonster(creature->getMonster()); }
};

/// Open ground east and south of the start, for as long as a test needs room.
struct Field
{
	Field()
	{
		for (uint16_t y = 100; y <= 102; ++y) {
			for (uint16_t x = 103; x <= 109; ++x) {
				grounds.emplace_back(Position{x, y, 7});
			}
		}
		for (const Position& pos : {Position{102, 101, 7}, Position{101, 102, 7}, Position{102, 102, 7}}) {
			grounds.emplace_back(pos);
		}
	}
	std::list<Ground> grounds;
};

/// A wall that runs north and south with a hook on its east side, or east and west with one on its south side, for as
/// long as it stands there.
struct Hook
{
	explicit Hook(const Position& pos, bool vertical = true) : tile{*g_game.map.getTile(pos)}
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(HOOK + 1);
		types[HOOK].id = HOOK;
		types[HOOK].blockSolid = true;
		types[HOOK].isVertical = vertical;
		types[HOOK].isHorizontal = !vertical;
		item = new Item(HOOK);
		tile.addThing(item);
	}
	~Hook() { tile.removeThing(item, 1); }

	static constexpr uint16_t HOOK = 111;
	Tile& tile;
	Item* item;
};

/// What a parcel is like in one test, and no longer.
struct ParcelType
{
	ParcelType() : before{type()} {}
	~ParcelType()
	{
		type().moveable = before.moveable;
		type().pickupable = before.pickupable;
		type().useable = before.useable;
		type().rotatable = before.rotatable;
		type().rotateTo = before.rotateTo;
		type().stackable = before.stackable;
		type().isHangable = before.isHangable;
	}
	static ItemType& type()
	{
		auto& types = Item::items.*access(ItemTypes{});
		types.resize(std::max<size_t>(types.size(), Parcel::BAG + 1));
		return types[Parcel::PARCEL];
	}

	struct Flags
	{
		explicit Flags(const ItemType& type) :
		    moveable{type.moveable},
		    pickupable{type.pickupable},
		    useable{type.useable},
		    rotatable{type.rotatable},
		    rotateTo{type.rotateTo},
		    stackable{type.stackable},
		    isHangable{type.isHangable}
		{}
		bool moveable, pickupable, useable, rotatable;
		uint16_t rotateTo;
		bool stackable, isHangable;
	} before;
};

/// Somebody in the game with a session, so that he sees the map around him and what he is told can be read.
struct Actor
{
	explicit Actor(const Position& pos, bool staff = false) : body{pos, session}, online{body.player, 2}
	{
		if (staff) {
			body.group.access = true;
			body.group.flags = PlayerFlag_CanPushAllCreatures;
		}
		if (!g_spells) {
			g_spells = new Spells();
		}
		if (!g_actions) {
			g_actions = new Actions();
		}
	}
	/// He has just used an item or made a step: what is refused is refused at once, what is not may wait.
	void isBusy() { body.player.setNextAction(OTSYS_TIME() + 1000); }
	bool stays() const { return !online.waits() && !online.walksThere(); }
	/// Whether he was told this since the last question.
	bool isTold(const std::string& text)
	{
		const auto& out = session->getCurrentBuffer();
		if (!out) {
			return false;
		}
		const std::string all{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		const size_t from = std::min(read, all.size());
		read = all.size();
		return all.find(text, from) != std::string::npos;
	}

	ProtocolGame_ptr session = std::make_shared<ProtocolGame>(nullptr);
	Pusher body;
	Online online;
	size_t read = 0;
};

/// The item is used on something: next to who uses it, as a rope, or in his sight, as a rune.
void giveAction(Item* item, bool fromAfar)
{
	auto action = new Action(nullptr);
	action->setAllowFarUse(fromAfar);
	g_actions->clear(false);
	g_actions->addActionId(action, 4711);
	g_actions->registerLuaEvent(action);
	g_actions->clearActionIdRange(action);
	item->setActionId(4711);
}

const std::string tooFar = "You are too far away.";
const std::string cannotThrow = "You cannot throw there.";
const std::string outOfReach = "Destination is out of range.";
const std::string notPossible = "Sorry, not possible.";
const std::string notMoveable = "You cannot move this object.";

/// A monster behind whom the lair's monster fights, whose summon that one is. It comes into sight, or it stood there
/// when the lair's monster was made its summon.
struct Master
{
	explicit Master(Lair& lair, bool comesIntoSight = true) : lair{lair}
	{
		monster->incrementReferenceCounter();
		BOOST_REQUIRE(g_game.map.placeCreature(lair.behind, monster, false, true));
		BOOST_REQUIRE(lair.monster->setMaster(monster));
		if (comesIntoSight) {
			lair.monster->onCreatureAppear(monster, false);
		}
	}
	~Master()
	{
		lair.monster->onRemoveCreature(monster, false);
		lair.monster->setMaster(nullptr);
		g_game.map.getQTNode(monster->getPosition().x, monster->getPosition().y)->removeCreature(monster);
		monster->getTile()->removeThing(monster, 0);
	}

	Lair& lair;
	Monster* monster = new Monster(&lair.type);
};

/// The monster belongs to a spawn two tiles north of it, and walks home from more than one tile away.
struct Home
{
	explicit Home(Lair& lair) : lair{lair}, spawn{lair.enemy, 1}
	{
		lair.monster->setSpawn(&spawn);
		lair.monster->setMasterPos(lair.enemy);
		ConfigManager::setNumber(ConfigManager::DEFAULT_WALKTOSPAWNRADIUS, 1);
	}
	~Home()
	{
		lair.monster->setSpawn(nullptr);
		ConfigManager::setNumber(ConfigManager::DEFAULT_WALKTOSPAWNRADIUS, radius);
	}

	Lair& lair;
	Spawn spawn;
	const int32_t radius = getNumber(ConfigManager::DEFAULT_WALKTOSPAWNRADIUS);
};

struct ClassicWalker : Walker
{
	ClassicWalker() : Walker(true) {}
};

struct ModernWalker : Walker
{
	ModernWalker() : Walker(false) {}
};

} // namespace

BOOST_AUTO_TEST_CASE(test_classic_step_is_ground_speed_over_speed)
{
	const auto& rules = walk::getRules(true);
	// cut to the millisecond, not rounded up to 50 ms
	BOOST_TEST(walk::getStepDuration(rules, 150, 220) == 681);
	BOOST_TEST(walk::getStepDuration(rules, 150, 900) == 166);
	BOOST_TEST(walk::getStepDuration(rules, 100, 1000) == 100);
}

BOOST_AUTO_TEST_CASE(test_classic_step_without_a_speed_to_divide_by)
{
	const auto& rules = walk::getRules(true);
	BOOST_TEST(walk::getStepDuration(rules, 0, 220) == 500);
	BOOST_TEST(walk::getStepDuration(rules, 0, 900) == 500);
	BOOST_TEST(walk::getStepDuration(rules, 150, 0) == 681);
}

BOOST_AUTO_TEST_CASE(test_modern_step_is_logarithmic_in_50_ms_beats)
{
	const auto& rules = walk::getRules(false);
	BOOST_TEST(walk::getStepDuration(rules, 150, 220) == 550);
	BOOST_TEST(walk::getStepDuration(rules, 150, 900) == 200);
	BOOST_TEST(walk::getStepDuration(rules, 0, 220) == 550);
}

BOOST_AUTO_TEST_CASE(test_diagonal_step_cost)
{
	BOOST_TEST(walk::getRules(true).diagonalCost == 2);
	BOOST_TEST(walk::getRules(false).diagonalCost == 3);
}

BOOST_AUTO_TEST_CASE(test_classic_base_speed_stops_at_level_341)
{
	const auto& rules = walk::getRules(true);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1) == 220);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 340) == 898);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 341) == 900);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 342) == 900);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1000) == 900);
	BOOST_TEST(rules.maxSpeed == 1000);
}

BOOST_AUTO_TEST_CASE(test_modern_base_speed_keeps_rising)
{
	const auto& rules = walk::getRules(false);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 342) == 902);
	BOOST_TEST(walk::getBaseSpeed(rules, 220, 1000) == 2218);
	BOOST_TEST(rules.maxSpeed == 1500);
}

BOOST_FIXTURE_TEST_CASE(test_classic_teleport_after_standing_still_costs_no_time, ClassicWalker)
{
	teleport(upstairs); // never walked since the login
	BOOST_TEST(player.getWalkDelay() == 0);
	standStill();
	teleport(start);
	BOOST_TEST(player.getWalkDelay() <= 0);
	teleport(east, true); // a script that wants it to look like a step
	BOOST_TEST(player.getWalkDelay() <= 0);
}

BOOST_FIXTURE_TEST_CASE(test_classic_step_still_counts_after_a_teleport, ClassicWalker)
{
	step(east);
	BOOST_TEST(player.getWalkDelay() > 600);
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 600);
	BOOST_TEST(player.getWalkDelay() <= 681);

	teleport(start);
	step(southEast); // diagonal: two steps
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 1300);
	BOOST_TEST(player.getWalkDelay() <= 1362);
}

BOOST_FIXTURE_TEST_CASE(test_modern_teleport_holds_the_next_step, ModernWalker)
{
	standStill();
	teleport(upstairs);
	BOOST_TEST(player.getWalkDelay() > 450);
	BOOST_TEST(player.getWalkDelay() <= 550);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_costs_the_pushed_no_time, ClassicWalker)
{
	Pusher other{southEast};
	standStill();
	push(start, east, other.player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() <= 0);
	push(east, start, other.player); // and again at once
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_classic_step_cannot_be_pushed_away, ClassicWalker)
{
	Pusher other{southEast};
	step(east);
	push(east, start, other.player); // not pushable before the step is over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_moves_himself_by_mouse_makes_a_step, ClassicWalker)
{
	standStill();
	push(start, east, player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_holds_the_next_step, ModernWalker)
{
	Pusher other{southEast};
	standStill();
	push(start, east, other.player);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 450);
	push(east, start, other.player);
	BOOST_TEST(player.getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_happens_at_once_every_time, ClassicWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	other.player.*access(IdleTime{}) = 60000;
	standStill();
	pusher.drag(start, east);
	BOOST_REQUIRE(player.getPosition() == east);
	pusher.drag(east, start);
	BOOST_REQUIRE(player.getPosition() == start);
	pusher.drag(start, east);
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(!pusher.waits());
	BOOST_TEST(other.player.getIdleTime() == 0); // who pushes is not idle
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_does_not_wait_for_the_pusher, ClassicWalker)
{
	Pusher other{southEast};
	other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
	standStill();
	push(start, east, other.player);
	BOOST_TEST(player.getPosition() == east);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_at_once_is_still_checked, ClassicWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, southEast); // no room: the pusher stands there
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(!pusher.waits()); // refused at once, not put off
	step(east);
	pusher.drag(east, start); // not pushable before the step is over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(!pusher.waits());
}

BOOST_FIXTURE_TEST_CASE(test_classic_drag_from_a_distance_is_refused_at_once, ClassicWalker)
{
	// two tiles off, and one tile off on another floor
	for (const Position& pos : {twoEast, upstairs}) {
		auto session = std::make_shared<ProtocolGame>(nullptr);
		Pusher other{pos, session};
		Online pusher{other.player, 1};
		standStill();
		pusher.drag(start, east);
		BOOST_TEST(!pusher.walksThere());
		other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
		pusher.drag(start, east);
		BOOST_TEST(!pusher.waits());
		BOOST_TEST(player.getPosition() == start);

		const auto& out = session->getCurrentBuffer();
		BOOST_REQUIRE(out);
		const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		BOOST_TEST(told.find("You are too far away.") != std::string::npos);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_waits_for_his_step_only, ClassicWalker)
{
	Online self{player, 1};
	player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item
	standStill();
	self.drag(start, east);
	BOOST_REQUIRE(player.getPosition() == east);
	BOOST_TEST(player.getWalkDelay() > 600);
	self.drag(east, start); // the step to the east is not over
	BOOST_TEST(player.getPosition() == east);
	BOOST_TEST(self.waits()); // how long is not checked: the player keeps only the id of what waits
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_diagonally_waits_one_step, ClassicWalker)
{
	Online self{player, 1};
	standStill();
	self.drag(start, southEast);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 600);
	BOOST_TEST(player.getWalkDelay() <= 681);
}

// A step by keyboard and a step of a walk the server makes are one and the same move (Creature::onWalk).
BOOST_FIXTURE_TEST_CASE(test_classic_diagonal_step_that_is_walked_still_costs_two, ClassicWalker)
{
	standStill();
	BOOST_REQUIRE(g_game.internalMoveCreature(&player, DIRECTION_SOUTHEAST, FLAG_IGNOREFIELDDAMAGE) ==
	              RETURNVALUE_NOERROR);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 1300);
	BOOST_TEST(player.getWalkDelay() <= 1362);
}

BOOST_FIXTURE_TEST_CASE(test_classic_self_drag_that_fails_changes_no_step, ClassicWalker)
{
	Pusher other{east};
	step(southEast); // diagonal: two steps
	standStill();
	push(southEast, east, player); // no room: somebody stands there
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getEventStepTicks() == 1362); // what the step before cost still counts
}

BOOST_FIXTURE_TEST_CASE(test_modern_player_who_drags_himself_diagonally_waits_a_diagonal_step, ModernWalker)
{
	standStill();
	push(start, southEast, player);
	BOOST_REQUIRE(player.getPosition() == southEast);
	BOOST_TEST(player.getWalkDelay() > 1550);
	BOOST_TEST(player.getWalkDelay() <= 1650);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_waits_a_second_and_for_the_pusher, ModernWalker)
{
	Pusher other{southEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, east);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(pusher.waits());

	other.player.setNextAction(OTSYS_TIME() + 1000);
	push(start, east, other.player);
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_modern_drag_from_a_distance_walks_there_first, ModernWalker)
{
	Pusher other{twoEast};
	Online pusher{other.player, 1};
	standStill();
	pusher.drag(start, southEast);
	BOOST_TEST(pusher.walksThere());
	other.player.onWalkComplete(); // he has arrived: the drag waits for its time now

	other.player.setNextAction(OTSYS_TIME() + 1000); // and he does not set out before he may act again
	pusher.drag(start, southEast);
	BOOST_TEST(pusher.waits());
	BOOST_TEST(!pusher.walksThere());
	BOOST_TEST(player.getPosition() == start);
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_drag_from_a_distance_is_refused_at_once, ClassicWalker)
{
	// two tiles off, and one tile off on another floor
	for (const Position& pos : {twoEast, upstairs}) {
		auto session = std::make_shared<ProtocolGame>(nullptr);
		Pusher other{pos, session};
		Online dragger{other.player, 1};
		Parcel parcel{start};
		dragger.drag(start, east);
		BOOST_TEST(!dragger.walksThere());
		other.player.setNextAction(OTSYS_TIME() + 1000); // he has just used an item or made a step
		dragger.drag(start, east);
		BOOST_TEST(!dragger.waits());
		BOOST_TEST(parcel.item->getPosition() == start);

		const auto& out = session->getCurrentBuffer();
		BOOST_REQUIRE(out);
		const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
		BOOST_TEST(told.find("You are too far away.") != std::string::npos);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_next_to_the_player_is_dragged, ClassicWalker)
{
	Online self{player, 1};
	Parcel parcel{east};
	self.drag(east, twoEast);
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_in_his_backpack_is_dragged, ClassicWalker)
{
	Online self{player, 1};
	Parcel parcel{player};
	self.drag(Parcel::inTheBag, twoEast);
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_modern_item_drag_from_a_distance_walks_there_first, ModernWalker)
{
	Online self{player, 1};
	Parcel parcel{twoEast};
	self.drag(twoEast, east);
	BOOST_TEST(self.walksThere());
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_no_player_from_a_distance, ClassicWalker)
{
	auto session = std::make_shared<ProtocolGame>(nullptr);
	Pusher other{twoEast, session};
	other.group.access = true;
	Online gamemaster{other.player, 1};
	standStill();
	gamemaster.drag(start, east);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(!gamemaster.walksThere());
	BOOST_TEST(!gamemaster.waits());

	const auto& out = session->getCurrentBuffer();
	BOOST_REQUIRE(out);
	const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
	BOOST_TEST(told.find("You are too far away.") != std::string::npos);
}

// A tutor is no staff in this sense: his group has flags of its own and no access.
BOOST_FIXTURE_TEST_CASE(test_classic_tutor_drags_no_monster_from_a_distance, ClassicWalker)
{
	group.flags = PlayerFlag_TalkOrangeHelpChannel | PlayerFlag_CannotBeMuted;
	Online tutor{player, 1};
	Placed placed{new Monster(new MonsterType()), twoEast};
	tutor.drag(twoEast, east);
	BOOST_TEST(placed.creature->getPosition() == twoEast);
	BOOST_TEST(!tutor.walksThere());
	BOOST_TEST(!tutor.waits());
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_a_monster_and_an_npc_from_a_distance_at_once, ClassicWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	gamemaster.isBusy();
	for (Creature* creature : std::initializer_list<Creature*>{new Monster(new MonsterType()), new Npc("Carl")}) {
		// some tiles off, and one tile off on another floor
		for (const auto& [from, to] :
		     {std::pair{Position{104, 101, 7}, Position{105, 101, 7}}, std::pair{upstairs, upstairsEast}}) {
			Placed placed{creature, from};
			gamemaster.online.drag(from, to);
			BOOST_TEST(creature->getPosition() == to);
			BOOST_TEST(gamemaster.stays());
			BOOST_TEST(gamemaster.body.player.getPosition() == southEast);
		}
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_nobody_from_a_distance_onto_a_stair_hole_or_teleporter,
                        ClassicWalker)
{
	Passages passages;
	teleport(southEast);
	Actor gamemaster{twoEast, true};
	Placed placed{new Npc("Carl"), start};
	for (const auto& [way, end] : passages.ways) {
		gamemaster.online.drag(start, way);
		BOOST_TEST(placed.creature->getPosition() == start);
	}
	gamemaster.online.drag(start, east); // and where it may stand, it goes
	BOOST_TEST(placed.creature->getPosition() == east);
}

// The view of a 7.x client ends nine tiles east of the player.
BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_nothing_out_of_his_view, ClassicWalker)
{
	const Position edge{110, 101, 7}, unseen{111, 101, 7}, beyond{112, 101, 7};
	Ground a{edge}, b{unseen}, c{beyond};
	Actor gamemaster{southEast, true};
	{
		Placed placed{new Monster(new MonsterType()), unseen};
		gamemaster.online.drag(unseen, beyond);
		BOOST_TEST(placed.creature->getPosition() == unseen);
		BOOST_TEST(gamemaster.isTold(tooFar));
		gamemaster.online.drag(unseen, edge);
		BOOST_TEST(placed.creature->getPosition() == unseen);
		BOOST_TEST(gamemaster.isTold(tooFar));
	}
	{
		Placed placed{new Monster(new MonsterType()), edge};
		gamemaster.online.drag(edge, unseen);
		BOOST_TEST(placed.creature->getPosition() == edge);
		BOOST_TEST(gamemaster.isTold(outOfReach));
	}
	{
		Parcel parcel{unseen};
		gamemaster.online.drag(unseen, edge);
		BOOST_TEST(parcel.item->getPosition() == unseen);
		BOOST_TEST(gamemaster.isTold(tooFar));
	}
	{
		Parcel parcel{edge};
		gamemaster.online.drag(edge, unseen);
		BOOST_TEST(parcel.item->getPosition() == edge);
		BOOST_TEST(gamemaster.isTold(outOfReach));
	}
	gamemaster.online.drag(southEast, unseen);
	BOOST_TEST(gamemaster.body.player.getPosition() == southEast);
	BOOST_TEST(gamemaster.isTold(outOfReach));
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_an_item_from_a_distance_at_once, ClassicWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	gamemaster.isBusy();
	// some tiles off, and one tile off on another floor
	for (const auto& [from, to] :
	     {std::pair{Position{104, 101, 7}, Position{105, 102, 7}}, std::pair{upstairs, upstairsEast}}) {
		Parcel parcel{from};
		gamemaster.online.drag(from, to);
		BOOST_TEST(parcel.item->getPosition() == to);
		BOOST_TEST(gamemaster.stays());
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_an_item_from_a_distance_into_his_bag, ClassicWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	Parcel inside{gamemaster.body.player};
	Parcel parcel{Position{108, 101, 7}};
	gamemaster.online.drag({108, 101, 7}, Parcel::inTheBag);
	BOOST_TEST(parcel.item->getHoldingPlayer() == &gamemaster.body.player);
	Parcel heavy{Position{108, 101, 7}};
	gamemaster.body.group.flags |= PlayerFlag_CannotPickupItem; // as the group gamemaster has it
	gamemaster.online.drag({108, 101, 7}, Parcel::inTheBag);
	BOOST_TEST((heavy.item->getPosition() == Position{108, 101, 7}));
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_part_of_a_stack_from_a_distance, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor gamemaster{southEast, true};
	Parcel parcel{Position{104, 101, 7}};
	type.type().stackable = true;
	parcel.item->setItemCount(10);
	gamemaster.online.drag({104, 101, 7}, {105, 101, 7});
	BOOST_TEST(parcel.item->getItemCount() == 9);
	Item* moved = g_game.map.getTile(105, 101, 7)->getTopDownItem();
	BOOST_REQUIRE(moved);
	BOOST_TEST(moved->getItemCount() == 1);
	g_game.internalRemoveItem(moved);
	parcel.item->setItemCount(1);
}

// How far he throws is measured from the item, as on the old server: six tiles. Farther off he puts it, and to
// another floor, whatever is in between or stands there.
BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_an_item_at_a_far_place, ClassicWalker)
{
	const Position from{109, 101, 7}, six{103, 101, 7}, seven{102, 101, 7};
	Field field;
	Actor gamemaster{southEast, true};
	Ground above{{109, 101, 6}}; // nothing flies over the wall
	Wall wall{{106, 101, 7}};
	Parcel parcel{from};
	gamemaster.online.drag(from, six);
	BOOST_TEST(parcel.item->getPosition() == from);
	BOOST_TEST(gamemaster.isTold(cannotThrow));
	gamemaster.online.drag(from, seven);
	BOOST_REQUIRE(parcel.item->getPosition() == seven);
	gamemaster.online.drag(seven, upstairs);
	BOOST_REQUIRE(parcel.item->getPosition() == upstairs);
	Wall solid{seven};
	gamemaster.online.drag(upstairs, seven);
	BOOST_TEST(parcel.item->getPosition() == seven);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_an_item_from_his_bag_at_a_far_place, ClassicWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	Parcel parcel{gamemaster.body.player};
	gamemaster.online.drag(Parcel::inTheBag, {109, 101, 7});
	BOOST_TEST((parcel.item->getPosition() == Position{109, 101, 7}));
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_no_item_that_cannot_be_picked_up_to_another_floor, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor gamemaster{southEast, true};
	Parcel parcel{upstairs};
	type.type().pickupable = false;
	gamemaster.online.drag(upstairs, east); // the floor he stands on, and not the one it lies on
	BOOST_TEST(parcel.item->getPosition() == upstairs);
	BOOST_TEST(gamemaster.isTold(outOfReach));
	gamemaster.online.drag(upstairs, upstairsEast);
	BOOST_TEST(parcel.item->getPosition() == upstairsEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_no_fixed_item_no_quest_item_and_no_other_item_than_he_named,
                        ClassicWalker)
{
	const Position from{104, 101, 7}, to{105, 101, 7};
	ParcelType type;
	Field field;
	Actor gamemaster{southEast, true};
	Parcel parcel{from};
	gamemaster.online.drag(from, to, 1); // another item lay there when he took it
	BOOST_TEST(parcel.item->getPosition() == from);
	BOOST_TEST(gamemaster.isTold(notPossible));
	type.type().moveable = false;
	gamemaster.online.drag(from, to);
	BOOST_TEST(parcel.item->getPosition() == from);
	BOOST_TEST(gamemaster.isTold(notPossible));
	type.type().moveable = true;
	parcel.item->setUniqueId(4711);
	gamemaster.online.drag(from, to);
	BOOST_TEST(parcel.item->getPosition() == from);
	BOOST_TEST(gamemaster.isTold(notMoveable));
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_takes_and_hangs_nothing_from_behind_the_wall, ClassicWalker)
{
	const Position wall{105, 102, 7}, floor{103, 101, 7};
	ParcelType type;
	Field field;
	for (const auto& [vertical, behind, front] : {std::tuple{true, Position{103, 102, 7}, Position{108, 102, 7}},
	                                              std::tuple{false, Position{107, 100, 7}, Position{107, 102, 7}}}) {
		Hook hook{wall, vertical};
		Parcel picture{wall};
		type.type().isHangable = true;
		{
			Actor gamemaster{behind, true};
			gamemaster.online.drag(wall, floor);
			BOOST_TEST(picture.item->getPosition() == wall);
			BOOST_TEST(gamemaster.isTold(notPossible));
		}
		Actor gamemaster{front, true};
		gamemaster.online.drag(wall, floor);
		BOOST_REQUIRE(picture.item->getPosition() == floor);
		gamemaster.online.drag(floor, wall);
		BOOST_REQUIRE(picture.item->getPosition() == wall);
		gamemaster.online.drag(wall, floor);
		Actor other{behind, true};
		other.online.drag(floor, wall);
		BOOST_TEST(picture.item->getPosition() == floor);
		BOOST_TEST(other.isTold(notPossible));
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_hangs_an_item_from_another_floor_without_picking_it_up, ClassicWalker)
{
	const Position wall{105, 101, 7};
	ParcelType type;
	Field field;
	Hook hook{wall};
	Actor gamemaster{{108, 101, 7}, true};
	Parcel inside{gamemaster.body.player};
	Parcel picture{upstairsEast};
	type.type().isHangable = true;
	gamemaster.online.drag(upstairsEast, wall);
	BOOST_TEST(picture.item->getPosition() == wall);
	BOOST_TEST(!picture.item->getHoldingPlayer());
	BOOST_TEST(gamemaster.stays());

	// the one hook holds one of them: the other is taken off, as when a player hangs one
	Parcel second{upstairsEast};
	gamemaster.online.drag(upstairsEast, wall);
	BOOST_TEST(second.item->getPosition() == wall);
	BOOST_TEST(picture.item->getPosition() == upstairsEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_drags_a_monster_off_its_loot_from_a_distance, ClassicWalker)
{
	constexpr uint16_t CREATURE = 0x63; // what a client names when it drags a creature
	const Position from{104, 101, 7}, to{105, 101, 7};
	Field field;
	Actor gamemaster{southEast, true};
	Placed placed{new Monster(new MonsterType()), from};
	Parcel loot{from};
	gamemaster.online.drag(from, to, CREATURE);
	BOOST_TEST(placed.creature->getPosition() == to);
	BOOST_TEST(loot.item->getPosition() == from);

	gamemaster.online.drag(to, from, CREATURE);
	gamemaster.online.drag(from, to); // a client that takes the loot first
	BOOST_TEST(loot.item->getPosition() == to);
	BOOST_TEST(placed.creature->getPosition() == from);
	gamemaster.online.drag(from, to);
	BOOST_TEST(placed.creature->getPosition() == to);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_a_creature_at_a_far_place, ClassicWalker)
{
	const Position from{104, 101, 7};
	Field field;
	Actor gamemaster{southEast, true};
	Wall solid{{109, 101, 7}};
	Placed occupant{new Monster(new MonsterType()), {108, 101, 7}};
	for (Creature* creature : std::initializer_list<Creature*>{new Monster(new MonsterType()), new Npc("Carl")}) {
		for (const Position& to : {Position{106, 101, 7}, upstairs, Position{109, 101, 7}, Position{108, 101, 7}}) {
			Placed placed{creature, from};
			gamemaster.online.drag(from, to);
			BOOST_TEST(creature->getPosition() == to);
		}
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_only_himself_through_a_teleporter_far_off, ClassicWalker)
{
	Passages passages;
	Actor gamemaster{southEast, true};
	{
		Placed placed{new Monster(new MonsterType()), twoEast};
		gamemaster.online.drag(twoEast, passages.teleporter);
		BOOST_TEST(placed.creature->getPosition() == twoEast);
		BOOST_TEST(gamemaster.isTold(notPossible));
		// and on a hole or a stair it stays
		gamemaster.online.drag(twoEast, passages.hole);
		BOOST_TEST(placed.creature->getPosition() == passages.hole);
	}
	{
		Placed placed{new Monster(new MonsterType()), twoEast};
		gamemaster.online.drag(twoEast, passages.stair);
		BOOST_TEST(placed.creature->getPosition() == passages.stair);
	}
	gamemaster.online.drag(southEast, passages.teleporter);
	BOOST_TEST(gamemaster.body.player.getPosition() == passages.teleporterEnd);
}

BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_himself_at_a_far_place, ClassicWalker)
{
	const Position far{108, 101, 7};
	Field field;
	Actor gamemaster{southEast, true};
	gamemaster.body.player.*access(LastStep{}) = OTSYS_TIME() - 10000;
	gamemaster.isBusy();
	gamemaster.online.drag(southEast, far);
	BOOST_REQUIRE(gamemaster.body.player.getPosition() == far);
	BOOST_TEST(gamemaster.body.player.getWalkDelay() <= 0); // a teleport is no step
	gamemaster.online.drag(far, upstairsEast);
	BOOST_TEST(gamemaster.body.player.getPosition() == upstairsEast);
}

// The old server's staff did this too (Game::onPrepareMoveThing, game.cpp:1473-1486).
BOOST_FIXTURE_TEST_CASE(test_classic_gamemaster_puts_a_player_next_to_him_at_a_far_place, ClassicWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	standStill();
	gamemaster.online.drag(start, {109, 101, 7});
	BOOST_REQUIRE((player.getPosition() == Position{109, 101, 7}));
	BOOST_TEST(player.getWalkDelay() <= 0);
	gamemaster.online.drag({109, 101, 7}, start); // and not from there: he is not next to him
	BOOST_TEST((player.getPosition() == Position{109, 101, 7}));
	BOOST_TEST(gamemaster.isTold(tooFar));
	teleport(start);
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_and_tutor_put_nothing_at_a_far_place, ClassicWalker)
{
	for (const uint64_t flags : {uint64_t{0}, uint64_t{PlayerFlag_TalkOrangeHelpChannel | PlayerFlag_CannotBeMuted}}) {
		Actor actor{southEast};
		actor.body.group.flags = flags;
		Field field;
		Placed placed{new Monster(new MonsterType()), twoEast};
		standStill();
		for (const Position& from : {start, twoEast, southEast}) {
			actor.online.drag(from, {105, 101, 7});
			BOOST_TEST(actor.isTold(outOfReach));
			BOOST_TEST(g_game.map.getTile(from)->getCreatureCount() == 1);
		}
		Parcel parcel{Position{104, 101, 7}};
		actor.online.drag({104, 101, 7}, {105, 101, 7});
		BOOST_TEST((parcel.item->getPosition() == Position{104, 101, 7}));
		BOOST_TEST(actor.isTold(tooFar));
	}
}

BOOST_FIXTURE_TEST_CASE(test_modern_gamemaster_walks_to_the_item_he_drags_and_puts_nobody_far_off, ModernWalker)
{
	Field field;
	Actor gamemaster{southEast, true};
	Parcel parcel{Position{104, 101, 7}};
	gamemaster.online.drag({104, 101, 7}, {105, 101, 7});
	BOOST_TEST(gamemaster.online.walksThere());
	BOOST_TEST((parcel.item->getPosition() == Position{104, 101, 7}));
	push(start, {105, 101, 7}, gamemaster.body.player);
	BOOST_TEST(player.getPosition() == start);
	BOOST_TEST(gamemaster.isTold(outOfReach));
}

BOOST_FIXTURE_TEST_CASE(test_classic_item_drag_does_not_wait_for_the_player, ClassicWalker)
{
	Field field;
	Actor actor{southEast};
	actor.isBusy();
	{
		Parcel parcel{east};
		actor.online.drag(east, twoEast);
		BOOST_TEST(parcel.item->getPosition() == twoEast);
		BOOST_TEST(!actor.online.waits());
	}
	Parcel parcel{actor.body.player};
	actor.online.drag(Parcel::inTheBag, twoEast);
	BOOST_TEST(parcel.item->getPosition() == twoEast);
	BOOST_TEST(!actor.online.waits());
}

BOOST_FIXTURE_TEST_CASE(test_modern_item_drag_waits_for_the_player, ModernWalker)
{
	Actor actor{southEast};
	actor.isBusy();
	Parcel parcel{east};
	actor.online.drag(east, twoEast);
	BOOST_TEST(parcel.item->getPosition() == east);
	BOOST_TEST(actor.online.waits());
}

BOOST_FIXTURE_TEST_CASE(test_classic_use_from_a_distance_is_refused_at_once, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor actor{southEast};
	Target target{{104, 102, 7}};
	// some tiles off, and one tile off on another floor
	for (const Position& far : {Position{104, 101, 7}, upstairs}) {
		Parcel parcel{far};
		type.type().useable = false;
		actor.online.use(far);
		BOOST_TEST(actor.isTold(tooFar));
		type.type().rotatable = true;
		type.type().rotateTo = Parcel::PARCEL;
		actor.online.rotate(far);
		BOOST_TEST(actor.isTold(tooFar));
		type.type().useable = true;
		actor.online.useWith(far, east);
		BOOST_TEST(actor.isTold(tooFar));
		actor.online.useWith(far, *target.creature);
		BOOST_TEST(actor.isTold(tooFar));
		actor.isBusy();
		actor.online.useWith(far, east);
		BOOST_TEST(actor.isTold(tooFar));
		BOOST_TEST(actor.stays());
		BOOST_TEST(parcel.item->getPosition() == far);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_use_on_something_far_off_is_refused_and_picks_nothing_up, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor actor{southEast};
	Parcel inside{actor.body.player};
	Parcel parcel{twoEast};
	Target target{{104, 101, 7}};
	type.type().useable = true;
	giveAction(parcel.item, false);
	actor.online.useWith(twoEast, {105, 101, 7});
	BOOST_TEST(actor.isTold(tooFar));
	actor.online.useWith(twoEast, *target.creature);
	BOOST_TEST(actor.isTold(tooFar));
	BOOST_TEST(actor.stays());
	BOOST_TEST(parcel.item->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_use_that_is_refused_for_another_reason_is_told_that_reason, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor actor{southEast};
	Parcel inside{actor.body.player};
	type.type().useable = true;
	Target target{{105, 101, 7}};
	{
		giveAction(inside.item, true);
		Wall wall{{103, 101, 7}};
		actor.online.useWith(Parcel::inTheBag, {105, 101, 7});
		BOOST_TEST(actor.isTold(cannotThrow));
		actor.online.useWith(Parcel::inTheBag, *target.creature);
		BOOST_TEST(actor.isTold(cannotThrow));
	}
	inside.item->removeAttribute(ITEM_ATTRIBUTE_ACTIONID);

	auto rune = new RuneSpell(nullptr);
	rune->setRuneItemId(Parcel::PARCEL);
	rune->setAllowFarUse(true);
	rune->setNeedTarget(true);
	g_spells->registerRuneLuaEvent(rune);
	actor.online.useWith(Parcel::inTheBag, Parcel::inTheBag);
	BOOST_TEST(actor.isTold("You can only use it on creatures."));
	actor.body.group.flags = PlayerFlag_CannotUseSpells; // as the group gamemaster has it
	actor.online.useWith(Parcel::inTheBag, east);
	BOOST_TEST(actor.isTold("You cannot use this object."));
	actor.online.useWith(Parcel::inTheBag, *target.creature);
	BOOST_TEST(actor.isTold("You cannot use this object."));
	g_spells->clear(false);
}

BOOST_FIXTURE_TEST_CASE(test_classic_use_within_reach_still_works, ClassicWalker)
{
	ParcelType type;
	Field field;
	Actor actor{southEast};
	Parcel parcel{twoEast};
	actor.isBusy(); // what is not refused waits for him
	type.type().useable = false;
	actor.online.use(twoEast);
	BOOST_TEST(actor.online.waits());
	actor.body.player.*access(ActionTask{}) = 0;
	type.type().useable = true;
	giveAction(parcel.item, false);
	actor.online.useWith(twoEast, start);
	BOOST_TEST(actor.online.waits());
	actor.body.player.*access(ActionTask{}) = 0;

	// a rune is used on what is in sight
	giveAction(parcel.item, true);
	actor.online.useWith(twoEast, {105, 101, 7});
	BOOST_TEST(actor.online.waits());
	BOOST_TEST(!actor.online.walksThere());
	actor.body.player.*access(ActionTask{}) = 0;
}

BOOST_FIXTURE_TEST_CASE(test_modern_use_from_a_distance_walks_there_first, ModernWalker)
{
	const Position far{104, 101, 7};
	ParcelType type;
	Field field;
	Actor actor{southEast};
	Online partner{player, 1};
	Parcel parcel{far};
	const auto walks = [&actor] {
		const bool result = actor.online.walksThere();
		actor.body.player.onWalkComplete(); // he has arrived
		return result;
	};
	actor.online.use(far);
	BOOST_TEST(walks());
	type.type().rotatable = true;
	type.type().rotateTo = Parcel::PARCEL;
	actor.online.rotate(far);
	BOOST_TEST(walks());
	actor.online.offer(far, player);
	BOOST_TEST(walks());
	type.type().useable = true;
	actor.online.useWith(far, east);
	BOOST_TEST(walks());
	Target target{{104, 102, 7}};
	actor.online.useWith(far, *target.creature);
	BOOST_TEST(walks());

	// and picks up what lies next to him before he goes to what he uses it on
	Parcel inside{actor.body.player};
	Parcel near{twoEast};
	giveAction(near.item, false);
	actor.online.useWith(twoEast, far);
	BOOST_TEST(walks());
	BOOST_TEST(near.item->getHoldingPlayer() == &actor.body.player);
}

BOOST_FIXTURE_TEST_CASE(test_classic_trade_is_offered_only_with_what_the_player_carries, ClassicWalker)
{
	Field field;
	Actor actor{southEast};
	Online partner{player, 1};
	for (const auto& [pos, answer] : {std::pair{Position{104, 101, 7}, tooFar}, std::pair{upstairs, tooFar},
	                                  std::pair{twoEast, notPossible}}) {
		Parcel parcel{pos};
		actor.online.offer(pos, player);
		BOOST_TEST(actor.isTold(answer));
		BOOST_TEST(actor.stays());
		BOOST_TEST(actor.body.player.getTradeState() == TRADE_NONE);
	}
	Parcel parcel{actor.body.player};
	actor.online.offer(Parcel::inTheBag, player);
	BOOST_TEST(actor.body.player.getTradeState() == TRADE_INITIATED);
	g_game.internalCloseTrade(&actor.body.player);
}

BOOST_FIXTURE_TEST_CASE(test_modern_trade_is_offered_with_what_lies_next_to_the_player, ModernWalker)
{
	Actor actor{southEast};
	Online partner{player, 1};
	Parcel parcel{twoEast};
	actor.online.offer(twoEast, player);
	BOOST_TEST(actor.body.player.getTradeState() == TRADE_INITIATED);
	g_game.internalCloseTrade(&actor.body.player);
}

BOOST_FIXTURE_TEST_CASE(test_classic_hanging_on_a_wall_far_off_is_refused_and_picks_nothing_up, ClassicWalker)
{
	const Position wall{105, 101, 7}, front{107, 101, 7}, next{108, 101, 7};
	ParcelType type;
	Field field;
	Actor actor{front};
	Hook hook{wall};
	Parcel inside{actor.body.player};
	Parcel picture{next};
	type.type().isHangable = true;
	actor.online.drag(next, wall);
	BOOST_TEST(actor.isTold(tooFar));
	BOOST_TEST(picture.item->getPosition() == next);
	actor.online.drag(Parcel::inTheBag, wall);
	BOOST_TEST(actor.isTold(tooFar));
	BOOST_TEST(inside.item->getHoldingPlayer() == &actor.body.player);
	BOOST_TEST(actor.stays());

	BOOST_REQUIRE(g_game.internalTeleport(&actor.body.player, {106, 101, 7}) == RETURNVALUE_NOERROR);
	actor.online.drag(Parcel::inTheBag, wall);
	BOOST_TEST(inside.item->getPosition() == wall);
}

BOOST_FIXTURE_TEST_CASE(test_modern_hanging_on_a_wall_far_off_walks_there_first, ModernWalker)
{
	ParcelType type;
	Field field;
	Actor actor{{108, 101, 7}};
	Hook hook{{105, 101, 7}};
	Parcel picture{actor.body.player};
	type.type().isHangable = true;
	actor.online.drag(Parcel::inTheBag, {105, 101, 7});
	BOOST_TEST(actor.online.walksThere());
}

BOOST_FIXTURE_TEST_CASE(test_modern_gamemaster_walks_to_the_monster_he_drags_too, ModernWalker)
{
	group.access = true;
	Online gamemaster{player, 1};
	Placed placed{new Monster(new MonsterType()), twoEast};
	gamemaster.drag(twoEast, east);
	BOOST_TEST(gamemaster.walksThere());
	BOOST_TEST(placed.creature->getPosition() == twoEast);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_ends_on_no_stair_hole_or_teleporter, ClassicWalker)
{
	Passages passages;
	Pusher other{southEast};
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, other.player);
		BOOST_TEST(player.getPosition() == start);
	}
}

// On the map every stair is also in the way of a path, and that has an answer of its own.
BOOST_FIXTURE_TEST_CASE(test_classic_pusher_is_told_it_is_not_possible, ClassicWalker)
{
	Passages passages;
	auto session = std::make_shared<ProtocolGame>(nullptr);
	Pusher other{southEast, session};
	Tile* stair = g_game.map.getTile(passages.stair);
	stair->setFlag(TILESTATE_BLOCKPATH);
	standStill();
	push(start, passages.stair, other.player);
	stair->resetFlag(TILESTATE_BLOCKPATH);
	BOOST_TEST(player.getPosition() == start);

	const auto& out = session->getCurrentBuffer();
	BOOST_REQUIRE(out);
	const std::string told{reinterpret_cast<const char*>(out->getOutputBuffer()), out->getLength()};
	BOOST_TEST(told.find("Sorry, not possible.") != std::string::npos);
	BOOST_TEST(told.find("There is not enough room.") == std::string::npos);
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_goes_through, ClassicWalker)
{
	Passages passages;
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, player);
		BOOST_TEST(player.getPosition() == end);
	}
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_goes_through, ModernWalker)
{
	Passages passages;
	Pusher other{southEast};
	for (const auto& [way, end] : passages.ways) {
		teleport(start);
		standStill();
		push(start, way, other.player);
		BOOST_TEST(player.getPosition() == end);
	}
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_onto_a_trap_ends_on_it, ClassicWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	push(start, world.trap, other.player);
	BOOST_TEST(world.isOpen());
	BOOST_TEST(player.getPosition() == world.trap); // it opened under him and he did not fall
}

BOOST_FIXTURE_TEST_CASE(test_classic_player_who_drags_himself_onto_a_trap_falls, ClassicWalker)
{
	TrapAndCarving world;
	standStill();
	push(start, world.trap, player);
	BOOST_TEST(player.getPosition() == world.trapBottom);
}

BOOST_FIXTURE_TEST_CASE(test_modern_push_onto_a_trap_falls, ModernWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	push(start, world.trap, other.player);
	BOOST_TEST(player.getPosition() == world.trapBottom);
}

BOOST_FIXTURE_TEST_CASE(test_classic_push_onto_a_ground_of_type_teleporter_goes_there, ClassicWalker)
{
	TrapAndCarving world;
	Pusher other{southEast};
	standStill();
	BOOST_REQUIRE(g_game.map.getTile(world.carving)->hasFlag(TILESTATE_TELEPORT));
	push(start, world.carving, other.player);
	BOOST_TEST(player.getPosition() == world.carving);
}

// With nobody on its floor to attack the old server's monster stood still (tf.com.pl monster.cpp:271, 303-306,
// 666-670).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_with_nobody_to_attack_takes_no_step, ClassicWalker)
{
	Lair lair;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE; // the fire beside it would not hurt it
	lair.foe.setParent(g_game.map.getTile(lair.above));
	lair.meet(); // it is awake: a player is in sight, on the floor above
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getTargetList().size() == 1u);
	BOOST_TEST(!lair.monster->getFollowCreature());
	BOOST_TEST(lair.monster->getPosition() == lair.den);
}

// A player in a protection zone, or one it could not see because he was invisible, was a target to the old server's
// monster, one it could not reach, and it stepped at random (tf.com.pl monster.cpp:147-157, 818-838, 884-919, 272-279).
// So it did also with an attack that is no melee one: it could not shoot at him either.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_sees_only_a_player_out_of_its_reach_steps_at_random, ClassicWalker)
{
	for (bool invisible : {false, true}) {
		for (bool shoots : {false, true}) {
			Lair lair;
			if (shoots) {
				lair.type.info.attackSpells.emplace_back().range = 7;
			}
			if (invisible) {
				BOOST_REQUIRE(lair.foe.addCondition(
				    Condition::createCondition(CONDITIONID_COMBAT, CONDITION_INVISIBLE, 60000)));
			} else {
				g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
			}
			lair.meet();
			lair.thinkAndWalk();
			BOOST_TEST(lair.monster->getTargetList().size() == 1u);
			BOOST_TEST(!lair.monster->getFollowCreature());
			BOOST_TEST(lair.monster->getPosition() == lair.fire); // the one tile next to it, and no field holds it back
			BOOST_TEST(lair.monster->getHealth() == 1000 - 20);

			lair.monster->onWalk(); // one step a second, and not before
			BOOST_TEST(lair.monster->getPosition() == lair.fire);
			lair.rest();
			lair.thinkAndWalk();
			BOOST_TEST(lair.monster->getPosition() == lair.den);
		}
	}
}

// None of these steps led into the zone (tf.com.pl monster.cpp:1407-1412).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_steps_at_random_beside_a_protection_zone_stays_out_of_it,
                        ClassicWalker)
{
	Lair lair{true};
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	g_game.map.getTile(lair.gap)->setFlag(TILESTATE_PROTECTIONZONE);
	g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
	lair.meet();
	for (int think = 0; think < 20; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getPosition() == (think % 2 == 0 ? lair.fire : lair.den));
		lair.rest();
	}
}

// It did so within nine columns and seven rows of him: from farther off he was nobody to it, and no step led it farther
// away (tf.com.pl monster.cpp:590-635, 666-672).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_at_random_only_near_the_player_out_of_its_reach, ClassicWalker)
{
	struct Place
	{
		int x, y;
		bool steps;
	};
	// It can step east, and where he stands farther off than seven rows, also north towards him.
	for (const auto& [x, y, steps] :
	     {Place{0, -7, true}, Place{0, -8, false}, Place{0, -9, false}, Place{9, 0, true}, Place{-9, 0, false}}) {
		Lair lair;
		lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
		Ground ground{Position(lair.den.x + x, lair.den.y + y, 7)};
		std::optional<Ground> north;
		if (y < -7) {
			north.emplace(lair.gap);
		}
		ground.tile->setFlag(TILESTATE_PROTECTIONZONE);
		lair.foe.setParent(ground.tile);
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getTargetList().size() == 1u);
		BOOST_TEST(lair.monster->getPosition() == (steps ? lair.fire : lair.den), "he stands at " << x << ", " << y);
		ground.tile->resetFlag(TILESTATE_PROTECTIONZONE);
	}
}

// One that flees took no random step: the old server's went on fleeing from him and stood at the farthest tile
// (tf.com.pl monster.cpp:884-919, 411-414). Here it stands at once.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_takes_no_random_step_near_a_player_out_of_its_reach,
                        ClassicWalker)
{
	for (bool invisible : {false, true}) {
		Lair lair;
		lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
		lair.type.info.runAwayHealth = 1000;
		if (invisible) {
			BOOST_REQUIRE(
			    lair.foe.addCondition(Condition::createCondition(CONDITIONID_COMBAT, CONDITION_INVISIBLE, 60000)));
		} else {
			g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
		}
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->isFleeing());
		BOOST_TEST(lair.monster->getTargetList().size() == 1u);
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
}

// Staff in ghost mode is nobody to a monster, and so is staff that nobody may attack.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_has_only_staff_near_it_takes_no_step, ClassicWalker)
{
	for (bool ghost : {true, false}) {
		Lair lair;
		lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
		if (ghost) {
			lair.foe.switchGhostMode();
		} else {
			lair.foes.flags = PlayerFlag_CannotBeAttacked;
		}
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getTargetList().size() == 1u);
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
}

// One it can attack stands beside the one in the zone: it takes no random step before the think that picks him.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_takes_no_random_step_before_it_picks_the_target_it_can_reach,
                        ClassicWalker)
{
	Lair lair;
	Ground ground{Position(lair.den.x - 1, lair.den.y - 2, 7)};
	Player second{nullptr};
	second.setGroup(&lair.foes);
	second.incrementReferenceCounter();
	second.setParent(ground.tile);
	g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
	lair.meet();
	lair.monster->onCreatureAppear(&second, false);
	BOOST_TEST(lair.monster->getTargetList().size() == 2u);
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	lair.monster->onThink(1000);
	BOOST_TEST(lair.monster->getFollowCreature() == &second);
	lair.monster->onRemoveCreature(&second, false);
}

// A summon that has lost its master stood on the old server (tf.com.pl monster.cpp:250, 271), whoever it saw.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_without_its_master_that_sees_a_player_in_a_zone_stands, ClassicWalker)
{
	Lair lair;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	BOOST_REQUIRE(lair.monster->setMaster(&player)); // who stands far away
	g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(!lair.monster->getFollowCreature());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	lair.monster->setMaster(nullptr);
}

// Nor did it walk back to where it came from (tf.com.pl Spawn::idle, spawn.cpp:384-399).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_with_nobody_to_attack_does_not_walk_home, ClassicWalker)
{
	Lair lair{true};
	Home home{lair};
	lair.meet();
	lair.monster->onRemoveCreature(&lair.foe, false); // the only player in sight logs out
	BOOST_TEST(!lair.monster->isWalkingToSpawn());
	BOOST_TEST(!lair.monster->walkToSpawn()); // nor when a script asks for it
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
}

// The old server's monster searched the way and made the step in one think, the way first (tf.com.pl
// monster.cpp:247-292).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_searches_its_way_in_the_think_that_picks_its_target, ClassicWalker)
{
	Lair lair{true};
	lair.meet();
	lair.monster->onThink(1000);
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.hasItsWay());
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.gap); // on its way, not on the fire beside it
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// A target picked between two thinks, when it moves or challenges the monster: the way is searched before the step.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_searches_its_way_before_the_step_that_follows_a_new_target, ClassicWalker)
{
	for (bool challenged : {false, true}) {
		Lair lair{true};
		lair.meet();
		if (challenged) {
			BOOST_REQUIRE(lair.monster->challengeCreature(&lair.foe, true));
		} else {
			const Tile* tile = lair.foe.getTile();
			lair.monster->onCreatureMove(&lair.foe, tile, lair.enemy, tile, lair.enemy, false);
		}
		BOOST_REQUIRE(lair.monster->getFollowCreature() == &lair.foe);
		lair.monster->onWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.gap);
		BOOST_TEST(lair.monster->getHealth() == 1000);
	}
}

// One that attacks nobody still follows whom it sees, and it is nobody's summon: it keeps its way.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_is_not_hostile_walks_its_way, ClassicWalker)
{
	Lair lair{true};
	lair.type.info.isHostile = false;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(!lair.monster->getAttackedCreature());
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.monster->getPosition() == lair.gap);
}

// The target logs out or changes the floor before the way to it is searched.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_whose_new_target_is_gone_before_its_step_stands, ClassicWalker)
{
	for (bool logsOut : {true, false}) {
		Lair lair{true};
		lair.meet();
		BOOST_REQUIRE(lair.monster->challengeCreature(&lair.foe, true));
		if (logsOut) {
			lair.monster->onRemoveCreature(&lair.foe, false);
		} else {
			const Tile* tile = lair.foe.getTile();
			lair.foe.setParent(g_game.map.getTile(upstairs)); // it changes the floor
			lair.monster->onCreatureMove(&lair.foe, lair.foe.getTile(), upstairs, tile, lair.enemy, true);
		}
		lair.monster->onWalk();
		BOOST_TEST(!lair.monster->getFollowCreature());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
}

// It has a target and no way to it: its random step is held back by no field (tf.com.pl monster.cpp:272-279). So with
// a melee attack and nothing else, and with no attack at all.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_without_a_way_to_its_target_steps_into_a_field_and_is_hurt, ClassicWalker)
{
	for (bool melee : {true, false}) {
		Lair lair;
		if (melee) {
			lair.addMeleeAttack();
		}
		lair.meet();
		lair.monster->onThink(1000);
		BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(!lair.searchIsDue()); // it has searched in this think, and does not again before its step
		lair.monster->onThink(1000);     // nor in the next think: a search would set the count to 0
		BOOST_TEST(lair.sinceItsSearch() == 1000u);
		lair.monster->onWalk();
		BOOST_TEST(lair.sinceItsSearch() == 1000u);
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
		BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
	}
}

// With two targets and no way to either it takes the other one in every think (Monster::searchTarget). The search
// for the new target stands for the periodic one, so it searches once in each of these thinks. It searches twice at
// most, in a think that searches the way to its target and then picks another one, because it found none or because
// it changes its target (Creature::onThink, then Monster::searchNewWay); under the stock rules it searches once a
// think.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_without_a_way_to_either_of_two_targets_steps_into_a_field, ClassicWalker)
{
	Lair lair;
	lair.addMeleeAttack();
	Player second{nullptr};
	second.setGroup(&lair.foes);
	second.incrementReferenceCounter();
	second.setParent(g_game.map.getTile(lair.enemy));
	lair.meet();
	lair.monster->onCreatureAppear(&second, false);
	BOOST_TEST(lair.monster->getTargetList().size() == 2u);

	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
	for (int think = 0; think < 4; ++think) {
		const Creature* before = lair.monster->getFollowCreature();
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature());
		BOOST_TEST(lair.monster->getFollowCreature() != before);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.sinceItsSearch() == 0u);
	}
	lair.monster->onRemoveCreature(&second, false);
}

// A wall in the gap: no way and no shot. Then the old server's monster stepped at random whatever it had to attack
// with (tf.com.pl monster.cpp:259-260, 131-145).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_cannot_see_its_target_steps_into_a_field_without_a_way, ClassicWalker)
{
	Lair lair{true};
	Wall wall{lair.gap};
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(!lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
}

// Without a way, but with an attack that is no melee one and its target in clear sight, the old server's monster
// stood and shot, a summon too (tf.com.pl monster.cpp:259-260, 131-145; monsters.cpp:506-567).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_can_shoot_at_its_target_takes_no_step_without_a_way, ClassicWalker)
{
	for (bool summoned : {false, true}) {
		Lair lair;
		lair.type.info.staticAttackChance = 0;
		lair.type.info.attackSpells.emplace_back().range = 7;
		if (summoned) {
			BOOST_REQUIRE(lair.monster->setMaster(&player));
			teleport(lair.behind);
		}
		lair.meet();
		if (summoned) {
			BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
		}
		for (int think = 0; think < 3; ++think) {
			lair.thinkAndWalk();
			BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
			BOOST_TEST(!lair.hasItsWay());
			BOOST_TEST(lair.monster->getPosition() == lair.den);
		}
		BOOST_TEST(lair.monster->getHealth() == 1000);

		if (summoned) {
			lair.monster->onRemoveCreature(&player, false);
			lair.monster->setMaster(nullptr);
		}
	}
}

// One attack that is no melee one was enough for that (tf.com.pl monsters.cpp:506-507): who hits and shoots stands.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_hits_and_shoots_takes_no_step_without_a_way, ClassicWalker)
{
	Lair lair;
	lair.addMeleeAttack();
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// A heal or a haste was enough too: every spell of the old server's monster stood among its attacks and made it one
// that can shoot (tf.com.pl monsters.cpp:552-553, 566-567). Here such a spell is one of its defenses.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_with_a_spell_among_its_defenses_takes_no_step_without_a_way, ClassicWalker)
{
	Lair lair;
	lair.addMeleeAttack();
	lair.type.info.defenseSpells.emplace_back().chance = 0; // it never comes to cast it
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// So was a spell the old server did not know (tf.com.pl monsters.cpp:552-553, 566-567). Such a one is not in the
// datapack: the monster's file says that it had one. With its target out of sight it steps at random all the same.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_had_a_distance_attack_takes_no_step_without_a_way, ClassicWalker)
{
	for (bool sees : {true, false}) {
		Lair lair{!sees};
		std::optional<Wall> wall;
		if (!sees) {
			wall.emplace(lair.gap);
		}
		lair.addMeleeAttack();
		lair.type.info.hasDistanceAttack = true;
		lair.meet();
		for (int think = 0; think < 3; ++think) {
			lair.thinkAndWalk();
			BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
			BOOST_TEST(!lair.hasItsWay());
			BOOST_TEST(lair.monster->getPosition() == (sees ? lair.den : lair.fire));
		}
	}
}

BOOST_AUTO_TEST_CASE(test_monster_file_says_that_the_monster_had_a_distance_attack)
{
	const auto file = std::filesystem::temp_directory_path() / "test_walkrules_monster.xml";
	Monsters monsters;
	for (const auto& [flag, had] : {std::pair{"distanceattack=\"1\"", true}, {"distanceattack=\"0\"", false},
	                                {"hostile=\"1\"", false}}) {
		std::ofstream{file} << "<monster name=\"Spirit\"><health now=\"1\" max=\"1\"/><flags><flag " << flag
		                    << "/></flags><look type=\"48\"/></monster>";
		const MonsterType* type = (monsters.*access(LoadMonster{}))(file.string(), "spirit", true);
		BOOST_REQUIRE(type);
		BOOST_TEST(type->info.hasDistanceAttack == had);
	}
	std::filesystem::remove(file);
}

// It keeps two tiles between itself and its target and stands there: the old server's monster had its way, took no
// step and only turned (tf.com.pl monster.cpp:446-462, 431-433, 293-295), and only who fought hand to hand stepped
// around its target (monster.cpp:1025-1033).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_at_its_wanted_distance_stands, ClassicWalker)
{
	Lair lair;
	lair.type.info.targetDistance = 2;
	lair.type.info.staticAttackChance = 0; // it steps around its target whenever it may
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// On its way to a target four tiles east of it, across the fire, it finds him at its wanted distance: the old
// server's monster dropped its way there (tf.com.pl monster.cpp:446-462, 431-433).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_finds_its_target_at_its_wanted_distance_drops_its_way, ClassicWalker)
{
	Lair lair;
	Ground one{Position(lair.fire.x + 1, lair.fire.y, 7)};
	Ground two{Position(lair.fire.x + 2, lair.fire.y, 7)};
	Ground three{Position(lair.fire.x + 3, lair.fire.y, 7)};
	lair.foe.setParent(three.tile);
	lair.type.info.targetDistance = 2;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay()); // two steps east, the first onto the fire

	lair.foe.setParent(one.tile);
	lair.monster->onCreatureMove(&lair.foe, one.tile, one.tile->getPosition(), three.tile, three.tile->getPosition(),
	                             false);
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// Who fights hand to hand and stands next to its target steps around it (tf.com.pl monster.cpp:1025-1033, 636-661).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_around_the_target_next_to_it_into_a_field, ClassicWalker)
{
	Lair lair{true};
	lair.type.info.staticAttackChance = 0;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
}

// Its target steps away from it. It does not step around him, which it does only next to him (tf.com.pl
// monster.cpp:1026), and it searches the way to him in its next think, not before its step, as under the stock
// rules. It searches once more in that think only where it then picks another target, because it found no way or
// because it changes its target.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_whose_target_steps_away_takes_no_step_before_its_think, ClassicWalker)
{
	Lair lair{true};
	lair.type.info.staticAttackChance = 0;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	lair.meet();
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay());

	const Tile* tile = lair.foe.getTile();
	lair.foe.setParent(g_game.map.getTile(lair.enemy));
	lair.monster->onCreatureMove(&lair.foe, lair.foe.getTile(), lair.enemy, tile, lair.gap, false);
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.gap);
}

// It keeps its distance and its target stands next to it: it steps away, and where it can get no farther it stands.
// Only who fought hand to hand stepped around its target (tf.com.pl monster.cpp:1026).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_keeps_its_distance_does_not_step_around_the_target_next_to_it,
                        ClassicWalker)
{
	Lair lair{true};
	lair.type.info.targetDistance = 4;
	lair.type.info.staticAttackChance = 0;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	lair.meet();
	lair.thinkAndWalk();
	BOOST_REQUIRE(lair.monster->getPosition() == lair.fire); // its step away, onto the one tile there is
	for (int think = 0; think < 3; ++think) {
		lair.rest();
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
}

// Running away and stepping back to its distance the old server's monster walked a way too, and no field was in it
// (tf.com.pl monster.cpp:411-419, 446-539).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_flees_and_keeps_its_distance_into_a_field, ClassicWalker)
{
	for (bool flees : {true, false}) {
		Lair lair;
		if (flees) {
			lair.type.info.runAwayHealth = 1000;
		} else {
			lair.type.info.targetDistance = 4; // and its target stands two tiles away
		}
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
		BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
	}
}

// Stepping back to its distance the old server's monster went only to a tile it could shoot at its target from, and
// stood where there was none (tf.com.pl monster.cpp:496-498, 529-533, 431-433). Its target stands two tiles west and
// three north of it: the wall in the gap is in the way of a shot from the fire, not of one from the den.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_back_to_its_distance_only_where_it_can_shoot, ClassicWalker)
{
	Lair lair{true};
	Wall wall{lair.gap};
	Ground ground{Position(lair.den.x - 2, lair.den.y - 3, 7)};
	lair.foe.setParent(ground.tile);
	lair.type.info.targetDistance = 4; // the fire lies farther from its target
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
		lair.rest();
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// So did one that fled (tf.com.pl monster.cpp:411-414, 496-498): the fire lies farther from its target, but it
// cannot shoot from there.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_steps_only_where_it_can_shoot, ClassicWalker)
{
	Lair lair{true};
	Wall wall{lair.gap};
	Ground ground{Position(lair.den.x - 2, lair.den.y - 3, 7)};
	lair.foe.setParent(ground.tile);
	lair.addMeleeAttack();
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
		lair.rest();
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// Its target comes round from the west, where a shot from the fire is free too, to where the wall is in its way: it
// drops the step it had found.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_drops_a_step_from_which_it_can_shoot_no_longer, ClassicWalker)
{
	Lair lair{true};
	Wall wall{lair.gap};
	Ground west{Position(lair.den.x - 2, lair.den.y, 7)};
	Ground ground{Position(lair.den.x - 2, lair.den.y - 3, 7)};
	lair.foe.setParent(west.tile);
	lair.type.info.targetDistance = 4; // the fire lies farther from its target, both times
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay()); // a step onto the fire, back to its distance

	lair.foe.setParent(ground.tile);
	lair.monster->onCreatureMove(&lair.foe, ground.tile, ground.tile->getPosition(), west.tile,
	                             west.tile->getPosition(), false);
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// It steps back to its distance as counted in tiles. It keeps two tiles between itself and its target, who stands
// south-west of it: the fire, the one tile next to it, lies two tiles east and one north of him. Measured straight
// that is farther than two, and the old server's monster did not go there (tf.com.pl monster.cpp:493).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_back_to_its_distance_counted_in_tiles, ClassicWalker)
{
	Lair lair;
	Ground southWest{Position(lair.den.x - 1, lair.den.y + 1, 7)};
	lair.foe.setParent(southWest.tile);
	lair.type.info.targetDistance = 2;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire); // and there it stands
		lair.rest();
	}
}

// Its target stands one tile west and two north of it, and a wall beside it: south of it lies the tile farthest from
// him, but the wall is in the way of a shot from there. It steps east, onto the fire, which is farther too and has a
// free shot, as the old server's monster looked at every tile around its target (tf.com.pl monster.cpp:487-520).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_back_beside_a_wall_another_way, ClassicWalker)
{
	Lair lair;
	Ground northWest{Position(lair.den.x - 1, lair.den.y - 2, 7)};
	Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
	Ground south{Position(lair.den.x, lair.den.y + 1, 7)};
	Wall wall{west.tile->getPosition()};
	lair.foe.setParent(northWest.tile);
	lair.type.info.targetDistance = 5;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// So does one that flees.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_flees_beside_a_wall_another_way, ClassicWalker)
{
	Lair lair;
	Ground northWest{Position(lair.den.x - 1, lair.den.y - 2, 7)};
	Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
	Ground south{Position(lair.den.x, lair.den.y + 1, 7)};
	Wall wall{west.tile->getPosition()};
	lair.foe.setParent(northWest.tile);
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// A wall where the fire burns as well: south of it it cannot shoot, and north of it, in the gap, it is nearer to its
// target. It stands.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_beside_a_wall_with_no_other_way_stands, ClassicWalker)
{
	for (bool flees : {true, false}) {
		Lair lair{true};
		Ground northWest{Position(lair.den.x - 1, lair.den.y - 2, 7)};
		Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
		Ground south{Position(lair.den.x, lair.den.y + 1, 7)};
		Wall wall{west.tile->getPosition()};
		Wall otherWall{lair.fire};
		lair.foe.setParent(northWest.tile);
		if (flees) {
			lair.type.info.runAwayHealth = 1000;
		} else {
			lair.type.info.targetDistance = 5;
			lair.type.info.attackSpells.emplace_back().range = 7;
		}
		lair.meet();
		for (int think = 0; think < 3; ++think) {
			lair.thinkAndWalk();
			BOOST_TEST(lair.hasItsWay());
			BOOST_TEST(lair.monster->getPosition() == lair.den);
			lair.rest();
		}
	}
}

// Its target stands two tiles north of it. West of it it cannot shoot, and south of it, where it would be farthest
// from him, is no tile to walk to: it steps east, whichever of west and east it looks at first (a random choice).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_another_way_only_where_it_can_walk, ClassicWalker)
{
	for (int trial = 0; trial < 20; ++trial) {
		Lair lair{true};
		Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
		Ground northWest{Position(lair.den.x - 1, lair.den.y - 1, 7)};
		Wall wall{northWest.tile->getPosition()};
		lair.type.info.targetDistance = 5;
		lair.type.info.attackSpells.emplace_back().range = 7;
		lair.meet();
		BOOST_REQUIRE(!g_game.isSightClear(west.tile->getPosition(), lair.enemy, true));
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
	}
}

// The old server's monster went only to a tile farther from its target than it stood (tf.com.pl monster.cpp:450-456,
// 493): it makes no step aside that ends nearer. It keeps three tiles between itself and its target, who stands two
// tiles east and two south of it: the fire lies nearer to him, and north of the fire lies a tile to go on to.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_steps_back_only_to_a_tile_farther_from_its_target, ClassicWalker)
{
	Lair lair;
	Ground southEast{Position(lair.den.x + 2, lair.den.y + 2, 7)};
	Ground northEast{Position(lair.fire.x, lair.fire.y - 1, 7)};
	lair.foe.setParent(southEast.tile);
	lair.type.info.targetDistance = 3;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
		lair.rest();
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// No distance holds back one that flees: it steps away also from a target that is far off. The old server's fled no
// farther than ten tiles measured straight (tf.com.pl monster.cpp:412, 493).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_steps_away_from_a_target_far_off, ClassicWalker)
{
	Lair lair;
	Ground farOff{Position(lair.den.x - 8, lair.den.y + 8, 7)};
	lair.foe.setParent(farOff.tile);
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// Between two steps away the old server's fleeing monster stood: it stepped around its target only while it
// attacked (tf.com.pl monster.cpp:1001, 1025-1033, 293-295).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_takes_no_step_between_two_steps_away, ClassicWalker)
{
	Lair lair{true};
	lair.type.info.runAwayHealth = 1000;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	lair.meet();
	lair.thinkAndWalk();
	BOOST_REQUIRE(lair.monster->getPosition() == lair.fire); // its step away from the target next to it
	for (int walk = 0; walk < 2; ++walk) {
		lair.rest();
		lair.monster->onWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
}

// The old server's fleeing monster made its next step when its last one was over (tf.com.pl monster.cpp:297-300): it
// waits for no think. Its target stands next to it, west of it, and two tiles lie east of it.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_takes_its_next_step_without_a_think, ClassicWalker)
{
	Lair lair;
	Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
	Ground beside{Position(lair.fire.x + 1, lair.fire.y, 7)};
	lair.foe.setParent(west.tile);
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	lair.thinkAndWalk();
	BOOST_REQUIRE(lair.monster->getPosition() == lair.fire);
	lair.monster->onWalk(); // its step is not over
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	lair.rest();
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == beside.tile->getPosition());
}

// Fleeing it hit who stood next to it: its attacks asked for the distance and not for what it was about (tf.com.pl
// monster.cpp:1293-1316, 1206-1231).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_hits_who_stands_next_to_it, ClassicWalker)
{
	for (bool nextToIt : {true, false}) {
		Lair lair{true};
		Hits hits{lair};
		lair.type.info.runAwayHealth = 1000;
		if (nextToIt) {
			lair.foe.setParent(g_game.map.getTile(lair.gap));
		}
		lair.meet();
		lair.monster->onThink(1000);
		BOOST_REQUIRE(lair.monster->isFleeing());
		BOOST_REQUIRE(lair.monster->getAttackedCreature() == &lair.foe);
		lair.monster->doAttacking(1000);
		BOOST_TEST(hits.count == (nextToIt ? 1 : 0));
	}
}

// The old server's fleeing monster walked to the farthest tile it found and stood there (tf.com.pl
// monster.cpp:411-414, 487-520, 431-433, 293-295): it steps onto the fire, which lies farther from its target, and
// not back.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_and_can_get_no_farther_stands, ClassicWalker)
{
	Lair lair;
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	for (int think = 0; think < 10; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
		lair.rest();
	}
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
}

// A wall where the fire burns: the one step it could make leads towards its target. It stands where it is, as one
// that has its way, and takes no random step either.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_takes_no_step_towards_its_target, ClassicWalker)
{
	Lair lair{true};
	Wall wall{lair.fire};
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
}

// Two more tiles lie east of the fire, and its target comes round to the far one: it drops the step it had found.
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_drops_a_step_that_leads_away_no_longer, ClassicWalker)
{
	Lair lair;
	Ground beside{Position(lair.fire.x + 1, lair.fire.y, 7)};
	Ground beyond{Position(lair.fire.x + 2, lair.fire.y, 7)};
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay()); // a step onto the fire, away from its target

	const Tile* tile = lair.foe.getTile();
	lair.foe.setParent(beyond.tile);
	lair.monster->onCreatureMove(&lair.foe, beyond.tile, beyond.tile->getPosition(), tile, lair.enemy, false);
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// Shut in when it starts to flee, it has found no way: it steps at random as soon as it can, as the old server's
// monster did with an empty way (tf.com.pl monster.cpp:259-260, 272-279).
BOOST_FIXTURE_TEST_CASE(test_classic_monster_that_flees_and_is_shut_in_steps_at_random_when_it_can, ClassicWalker)
{
	Lair lair;
	lair.type.info.runAwayHealth = 1000;
	{
		Wall wall{lair.fire};
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// A summon with nobody to attack walks to its master, as on the old server (tf.com.pl monster.cpp:407-409).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_with_nobody_to_attack_follows_its_master, ClassicWalker)
{
	Lair lair{true};
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind); // three tiles away: one more than it keeps
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &player);
	BOOST_TEST(lair.monster->getPosition() == lair.gap);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// One that is told to attack walks its way to its target.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_with_a_target_walks_its_way_to_it, ClassicWalker)
{
	Lair lair{true};
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.monster->getPosition() == lair.gap);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// Without a way to its master the old server's summon stood: the random step was for a target out of reach (tf.com.pl
// monster.cpp:259, 293-295).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_of_a_monster_without_a_way_to_its_master_stands, ClassicWalker)
{
	Lair lair;
	Master master{lair};
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature() == master.monster);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// A player's summon that is told to attack and finds no way steps without one, as the old server's did (tf.com.pl
// monster.cpp:272-279).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_without_a_way_to_its_target_steps_into_a_field, ClassicWalker)
{
	Lair lair;
	lair.addMeleeAttack();
	lair.type.info.staticAttackChance = 0;
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind); // its master comes into sight
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe)); // as Creature::setAttackedCreature of its master does
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(!lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	BOOST_TEST(lair.monster->getHealth() == 1000 - 20);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// A monster's summon took that step too (tf.com.pl monster.cpp:259, 272-279). It is made a summon where it stands
// (Monster::onThinkDefense), with its master in sight: so also before either of them has moved.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_of_a_monster_without_a_way_to_its_target_steps_into_a_field, ClassicWalker)
{
	for (bool comesIntoSight : {true, false}) {
		Lair lair;
		lair.addMeleeAttack();
		Master master{lair, comesIntoSight};
		lair.meet();
		BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
		BOOST_TEST(lair.monster->getHealth() == 1000 - 20);
	}
}

// Its master stops his attack before its next step: with nobody to attack it stood (tf.com.pl monster.cpp:1129-1134,
// 1062-1081, 293-295). Until its next think it still follows the target it had.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_without_a_way_whose_master_stops_his_attack_stands, ClassicWalker)
{
	Lair lair;
	lair.addMeleeAttack();
	Master master{lair};
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.monster->onThink(1000);
	BOOST_REQUIRE(!lair.hasItsWay());

	BOOST_REQUIRE(master.monster->setAttackedCreature(nullptr)); // his summons stop with him
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);
}

// With its master out of sight the old server's summon searched no way and made no step without one (tf.com.pl
// monster.cpp:250, 846-853).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_without_its_master_in_sight_takes_no_step_without_a_way, ClassicWalker)
{
	Lair lair;
	BOOST_REQUIRE(lair.monster->setMaster(&player)); // who stands far away
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	for (int think = 0; think < 3; ++think) {
		lair.thinkAndWalk();
		BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
		BOOST_TEST(!lair.hasItsWay());
		BOOST_TEST(lair.monster->getPosition() == lair.den);
	}
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.monster->setMaster(nullptr);
}

// Next to its target the old server's summon stood: only a monster that was nobody's stepped around whom it fought
// (tf.com.pl monster.cpp:924-956, 1025-1033).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_next_to_its_target_stands, ClassicWalker)
{
	Lair lair{true};
	lair.type.info.staticAttackChance = 0;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// Its target, three tiles east of it across the fire, is gone before its next step: the old server's summon dropped
// its way at once (tf.com.pl monster.cpp:846-858, 1075-1081, 398-401).
BOOST_FIXTURE_TEST_CASE(test_classic_summon_whose_target_is_gone_drops_its_way, ClassicWalker)
{
	Lair lair;
	Ground one{Position(lair.fire.x + 1, lair.fire.y, 7)};
	Ground two{Position(lair.fire.x + 2, lair.fire.y, 7)};
	lair.addMeleeAttack();
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind); // its master comes into sight
	lair.foe.setParent(two.tile);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay()); // two steps east, the first onto the fire

	lair.monster->onRemoveCreature(&lair.foe, false); // he logs out
	lair.monster->onWalk();
	BOOST_TEST(!lair.monster->getFollowCreature());
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// So it did when its master stopped his attack (tf.com.pl creature.cpp:129-144, monster.cpp:1129-1134, 1062-1081).
// Until its next think it still follows the target it had.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_whose_master_stops_his_attack_drops_its_way, ClassicWalker)
{
	Lair lair;
	Ground one{Position(lair.fire.x + 1, lair.fire.y, 7)};
	Ground two{Position(lair.fire.x + 2, lair.fire.y, 7)};
	lair.addMeleeAttack();
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind); // its master comes into sight
	lair.foe.setParent(two.tile);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_REQUIRE(lair.hasItsWay()); // two steps east, the first onto the fire

	BOOST_REQUIRE(player.setAttackedCreature(nullptr)); // his summons stop with him
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

// His master attacks the same target again before the summon's next think: it searches its way anew in that think and
// walks on.
BOOST_FIXTURE_TEST_CASE(test_classic_summon_whose_master_attacks_again_walks_on, ClassicWalker)
{
	Lair lair;
	Ground one{Position(lair.fire.x + 1, lair.fire.y, 7)};
	Ground two{Position(lair.fire.x + 2, lair.fire.y, 7)};
	lair.addMeleeAttack();
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind); // its master comes into sight
	lair.foe.setParent(two.tile);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.monster->onThink(1000);
	BOOST_REQUIRE(lair.hasItsWay()); // two steps east, the first onto the fire

	BOOST_REQUIRE(player.setAttackedCreature(nullptr));
	lair.monster->onWalk(); // it drops its way and stands
	BOOST_REQUIRE(lair.monster->getPosition() == lair.den);

	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.fire);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_with_nobody_to_attack_wanders, ModernWalker)
{
	for (bool above : {false, true}) {
		Lair lair;
		lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
		if (above) {
			lair.foe.setParent(g_game.map.getTile(lair.above)); // no range to stay in
		} else {
			g_game.map.getTile(lair.enemy)->setFlag(TILESTATE_PROTECTIONZONE);
		}
		lair.meet();
		lair.thinkAndWalk();
		BOOST_TEST(!lair.monster->getFollowCreature());
		BOOST_TEST(lair.monster->getPosition() == lair.fire);
	}
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_with_nobody_to_attack_walks_home, ModernWalker)
{
	Lair lair{true};
	Home home{lair};
	lair.meet();
	lair.monster->onRemoveCreature(&lair.foe, false);
	BOOST_TEST(lair.monster->isWalkingToSpawn());
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.gap);
}

// The way to a new target is searched a think later, and the step before is a random one.
BOOST_FIXTURE_TEST_CASE(test_modern_monster_steps_at_random_before_its_way_is_searched, ModernWalker)
{
	Lair lair{true};
	lair.meet();
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == &lair.foe);
	BOOST_TEST(!lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.gap); // the one tile next to it that does not burn
	lair.monster->onThink(1000);
	BOOST_TEST(lair.hasItsWay());
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_at_its_wanted_distance_steps_at_random, ModernWalker)
{
	Lair lair;
	lair.type.info.targetDistance = 2;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	lair.meet();
	lair.monster->onThink(1000);
	lair.thinkAndWalk(); // the way is searched in its second think
	BOOST_TEST(!lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_that_can_shoot_at_its_target_steps_at_random_without_a_way, ModernWalker)
{
	Lair lair;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	lair.meet();
	lair.thinkAndWalk();
	lair.thinkAndWalk(); // the way is searched in its second think
	BOOST_TEST(!lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

BOOST_FIXTURE_TEST_CASE(test_modern_summon_next_to_its_target_steps_around_it_but_into_no_field, ModernWalker)
{
	Lair lair{true};
	lair.type.info.staticAttackChance = 0;
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	teleport(lair.behind);
	lair.meet();
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.den);
	BOOST_TEST(lair.monster->getHealth() == 1000);

	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE; // the fire does not hurt this one
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.fire);

	lair.monster->onRemoveCreature(&player, false);
	lair.monster->setMaster(nullptr);
}

BOOST_FIXTURE_TEST_CASE(test_modern_summon_of_a_monster_without_a_way_to_its_master_steps_at_random, ModernWalker)
{
	Lair lair;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	Master master{lair};
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getFollowCreature() == master.monster);
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_that_flees_steps_aside_between_two_steps_away, ModernWalker)
{
	Lair lair;
	lair.type.info.runAwayHealth = 1000;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	lair.meet();
	lair.thinkAndWalk(); // at random, before its way is searched
	lair.rest();
	lair.thinkAndWalk(); // its step away
	BOOST_REQUIRE(lair.hasItsWay());
	BOOST_REQUIRE(lair.monster->getPosition() == lair.den);
	lair.rest();
	lair.monster->onWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// Its next step away is searched in its next think.
BOOST_FIXTURE_TEST_CASE(test_modern_monster_that_flees_takes_its_next_step_after_a_think, ModernWalker)
{
	Lair lair;
	Ground west{Position(lair.den.x - 1, lair.den.y, 7)};
	Ground beside{Position(lair.fire.x + 1, lair.fire.y, 7)};
	lair.foe.setParent(west.tile);
	lair.type.info.runAwayHealth = 1000;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE;
	lair.meet();
	lair.monster->onThink(1000);
	lair.thinkAndWalk(); // the way is searched in its second think
	BOOST_REQUIRE(lair.monster->getPosition() == lair.fire);
	lair.rest();
	lair.monster->onWalk();
	BOOST_TEST(lair.searchIsDue());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == beside.tile->getPosition());
}

BOOST_FIXTURE_TEST_CASE(test_modern_monster_that_flees_makes_no_melee_attack, ModernWalker)
{
	Lair lair{true};
	Hits hits{lair};
	lair.foe.setParent(g_game.map.getTile(lair.gap));
	lair.meet();
	lair.monster->onThink(1000);
	lair.type.info.runAwayHealth = 1000;
	lair.monster->doAttacking(1000);
	BOOST_TEST(hits.count == 0);
	lair.type.info.runAwayHealth = 0; // it flees no longer
	lair.monster->doAttacking(1000);
	BOOST_TEST(hits.count == 1);

	lair.type.info.runAwayHealth = 1000; // fleeing again, it still makes any other attack at who stands next to it
	lair.type.info.attackSpells.back().isMelee = false;
	lair.type.info.attackSpells.back().speed = 1000;
	lair.monster->doAttacking(1000);
	BOOST_TEST(hits.count == 2);
}

// A wall where the fire burns: where it can get no farther it steps towards its target.
BOOST_FIXTURE_TEST_CASE(test_modern_monster_that_flees_and_can_get_no_farther_steps_towards_its_target, ModernWalker)
{
	Lair lair{true};
	Wall wall{lair.fire};
	lair.type.info.runAwayHealth = 1000;
	lair.meet();
	lair.thinkAndWalk(); // at random, before its way is searched: into the gap, next to its target
	lair.rest();
	lair.thinkAndWalk(); // its step away
	BOOST_REQUIRE(lair.monster->getPosition() == lair.den);
	lair.rest();
	lair.thinkAndWalk();
	BOOST_TEST(lair.monster->getPosition() == lair.gap);
}

// It steps back to its distance also onto a tile it cannot shoot at its target from: the wall in the gap is in the
// way of a shot from the fire.
BOOST_FIXTURE_TEST_CASE(test_modern_monster_steps_back_to_its_distance_also_where_it_cannot_shoot, ModernWalker)
{
	Lair lair{true};
	Wall wall{lair.gap};
	Ground ground{Position(lair.den.x - 2, lair.den.y - 3, 7)};
	lair.foe.setParent(ground.tile);
	lair.type.info.targetDistance = 4;
	lair.type.info.attackSpells.emplace_back().range = 7;
	lair.type.info.damageImmunities = COMBAT_FIREDAMAGE; // the fire does not hold this one back
	lair.meet();
	lair.monster->onThink(1000); // the way is searched a think later
	lair.thinkAndWalk();
	BOOST_TEST(lair.hasItsWay());
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
}

// Without a way: at random with no way to its target, running away and stepping back to its distance.
BOOST_FIXTURE_TEST_CASE(test_modern_monster_takes_no_step_into_a_field_without_a_way, ModernWalker)
{
	enum Kind { NO_WAY, FLEES, KEEPS_DISTANCE };
	for (Kind kind : {NO_WAY, FLEES, KEEPS_DISTANCE}) {
		Lair lair;
		if (kind == FLEES) {
			lair.type.info.runAwayHealth = 1000;
		} else if (kind == KEEPS_DISTANCE) {
			lair.type.info.targetDistance = 4; // and its target stands two tiles away
		}
		lair.meet();
		for (int think = 0; think < 3; ++think) {
			lair.thinkAndWalk();
			BOOST_TEST(lair.monster->getPosition() == lair.den);
		}
		BOOST_TEST(lair.monster->getHealth() == 1000);
	}
}
