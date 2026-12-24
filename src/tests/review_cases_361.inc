
// ---------------------------------------------------------------------------------------------------------------
// Review of 4b3145a3 (fix361-review): the cases below are not part of the engine's suite. They drive the real
// calls (Monster::onCreatureAppear, Monster::onThink, Monster::onWalk) and read the state the engine sets itself.
// ---------------------------------------------------------------------------------------------------------------

struct HasFollowPath
{
	using type = bool Creature::*;
	friend type access(HasFollowPath);
};
template struct PrivateAccess<HasFollowPath, &Creature::hasFollowPath>;

namespace {

struct State
{
	const Creature* follow;
	bool updating;
	bool hasPath;
	Position pos;
	int32_t health;
};

State stateOf(Monster* monster)
{
	return {monster->getFollowCreature(), monster->*access(UpdatingPath{}), monster->*access(HasFollowPath{}),
	        monster->getPosition(), monster->getHealth()};
}

void say(const char* when, const Lair& lair, const State& s, const Creature* second = nullptr)
{
	const char* who = !s.follow ? "nobody" : s.follow == &lair.foe ? "foe 1" : s.follow == second ? "foe 2" : "?";
	std::cout << "    " << when << ": follows " << who << ", isUpdatingPath " << s.updating << ", hasFollowPath "
	          << s.hasPath << ", stands on " << (s.pos == lair.fire ? "FIRE" : s.pos == lair.den ? "den" : "?")
	          << ", health " << s.health << std::endl;
}

} // namespace

// Control. ONE target, no way to it, melee monster. Real calls only.
BOOST_FIXTURE_TEST_CASE(review_one_target_without_a_way, ClassicWalker)
{
	std::cout << "review_one_target_without_a_way" << std::endl;
	Lair lair;
	lair.type.info.targetDistance = 1;
	Group foes{};
	lair.foe.setGroup(&foes);
	lair.monster->onCreatureAppear(&lair.foe, false);
	BOOST_TEST(lair.monster->getTargetList().size() == 1u);

	lair.monster->onThink(1000); // picks the target (Monster::onThink -> searchTarget -> setFollowCreature)
	State s = stateOf(lair.monster);
	say("after think 1", lair, s);
	BOOST_TEST(s.follow == &lair.foe);
	BOOST_TEST(s.updating);
	BOOST_TEST(!s.hasPath);

	lair.monster->onWalk(); // the step before the way is searched
	s = stateOf(lair.monster);
	say("after walk 1 ", lair, s);
	BOOST_TEST(s.pos == lair.den);

	lair.monster->onThink(1000); // the way is searched: there is none
	s = stateOf(lair.monster);
	say("after think 2", lair, s);
	BOOST_TEST(s.follow == &lair.foe);
	BOOST_TEST(!s.updating);
	BOOST_TEST(!s.hasPath);

	lair.monster->onWalk(); // no field holds it back now
	s = stateOf(lair.monster);
	say("after walk 2 ", lair, s);
	BOOST_TEST(s.pos == lair.fire);
	BOOST_TEST(s.health == 1000 - 20);
}

// TWO targets, no way to either, melee monster. Monster::onThink picks the other target in every think
// (monster.cpp:771-772 -> searchTarget, 571-575), and Creature::setFollowCreature arms the state again.
BOOST_FIXTURE_TEST_CASE(review_two_targets_without_a_way, ClassicWalker)
{
	std::cout << "review_two_targets_without_a_way" << std::endl;
	Lair lair;
	lair.type.info.targetDistance = 1;
	Group foes{};
	lair.foe.setGroup(&foes);
	Player second{nullptr};
	second.setGroup(&foes);
	second.setParent(g_game.map.getTile(lair.enemy));
	lair.monster->onCreatureAppear(&lair.foe, false);
	lair.monster->onCreatureAppear(&second, false);
	BOOST_TEST(lair.monster->getTargetList().size() == 2u);

	int armed = 0;
	int switched = 0;
	int stepsIntoFire = 0;
	const Creature* before = nullptr;
	for (int think = 1; think <= 30; ++think) {
		lair.monster->onThink(1000);
		State s = stateOf(lair.monster);
		if (think <= 6) {
			say(("after think " + std::to_string(think)).c_str(), lair, s, &second);
		}
		armed += s.follow && s.updating && !s.hasPath;
		switched += think > 1 && s.follow != before;
		before = s.follow;

		lair.monster->onWalk();
		s = stateOf(lair.monster);
		if (think <= 6) {
			say(("after walk  " + std::to_string(think)).c_str(), lair, s, &second);
		}
		stepsIntoFire += s.pos == lair.fire;
	}
	std::cout << "    30 thinks, each followed by a walk: state (followCreature && isUpdatingPath && !hasFollowPath) "
	          << "after the think in " << armed << " of 30; target switched in " << switched
	          << " of 29; walks that ended on the fire: " << stepsIntoFire << " of 30" << std::endl;
	// what the rule of #361 asks for: it has a target and no way, so the fire does not hold it back
	BOOST_TEST(lair.monster->getPosition() == lair.fire);
	BOOST_TEST(stepsIntoFire > 0);

	lair.follow(nullptr);
	lair.monster->*access(AttackedCreature{}) = nullptr;
}

// A monster that keeps two tiles between itself and its target, the target two tiles away in free sight: the
// search of its way (Creature::goToFollowCreature -> Monster::getDistanceStep) finds nothing to do and leaves
// hasFollowPath false.
BOOST_FIXTURE_TEST_CASE(review_one_target_at_the_wanted_distance, ClassicWalker)
{
	std::cout << "review_one_target_at_the_wanted_distance" << std::endl;
	Lair lair;
	lair.type.info.targetDistance = 2;
	Group foes{};
	lair.foe.setGroup(&foes);
	lair.monster->onCreatureAppear(&lair.foe, false);

	lair.monster->onThink(1000);
	State s = stateOf(lair.monster);
	say("after think 1", lair, s);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 1 ", lair, s);
	BOOST_TEST(s.pos == lair.den);

	lair.monster->onThink(1000);
	s = stateOf(lair.monster);
	say("after think 2", lair, s);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 2 ", lair, s);
	BOOST_TEST(s.pos == lair.den); // the old server's monster stood still here (monster.cpp:286-296)

	lair.follow(nullptr);
	lair.monster->*access(AttackedCreature{}) = nullptr;
}

// The fixture of the commit's own test, unchanged (the monster keeps four tiles, its target stands two away), but
// with the real calls in place of the two writes to isUpdatingPath.
BOOST_FIXTURE_TEST_CASE(review_the_fixture_of_the_new_test_with_real_calls, ClassicWalker)
{
	std::cout << "review_the_fixture_of_the_new_test_with_real_calls" << std::endl;
	Lair lair;
	Group foes{};
	lair.foe.setGroup(&foes);
	lair.monster->onCreatureAppear(&lair.foe, false);

	lair.monster->onThink(1000);
	State s = stateOf(lair.monster);
	say("after think 1", lair, s);
	BOOST_TEST(s.updating);
	BOOST_TEST(!s.hasPath);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 1 ", lair, s);
	BOOST_TEST(s.pos == lair.den);

	lair.monster->onThink(1000);
	s = stateOf(lair.monster);
	say("after think 2", lair, s);
	// the commit's test says of this moment: "the way is searched and there is none"
	BOOST_TEST(!s.hasPath);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 2 ", lair, s);

	lair.follow(nullptr);
	lair.monster->*access(AttackedCreature{}) = nullptr;
}

// A player's summon that is told to attack (Creature::setAttackedCreature of the master sets it on the summon,
// creature.cpp:1029-1031). Its next think follows the target (monster.cpp:766-768); until the think after, the
// step it can take is the dance step (monster.cpp:1180-1199), and that asks Monster::canWalkTo too.
BOOST_FIXTURE_TEST_CASE(review_summon_told_to_attack_dances, ClassicWalker)
{
	std::cout << "review_summon_told_to_attack_dances" << std::endl;
	Lair lair;
	lair.type.info.targetDistance = 1;
	lair.type.info.staticAttackChance = 0; // it dances whenever it can
	Group foes{};
	lair.foe.setGroup(&foes);
	lair.foe.incrementReferenceCounter(); // a summon without a way lets go of its target (monster.cpp:591-592)
	lair.foe.incrementReferenceCounter();
	BOOST_REQUIRE(lair.monster->setMaster(&player));
	lair.monster->onCreatureAppear(&player, false); // Monster::onCreatureEnter: the master is in range
	lair.monster->onCreatureAppear(&lair.foe, false);
	BOOST_REQUIRE(lair.monster->setAttackedCreature(&lair.foe));

	lair.monster->onThink(1000);
	State s = stateOf(lair.monster);
	say("after think 1", lair, s);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 1 ", lair, s);
	BOOST_TEST(s.pos == lair.den);

	lair.monster->onThink(1000);
	s = stateOf(lair.monster);
	say("after think 2", lair, s);
	lair.monster->onWalk();
	s = stateOf(lair.monster);
	say("after walk 2 ", lair, s);
	BOOST_TEST(s.pos == lair.fire);

	lair.follow(nullptr);
	lair.monster->*access(AttackedCreature{}) = nullptr;
	lair.monster->setMaster(nullptr);
}
