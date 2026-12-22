#define BOOST_TEST_MODULE dbtransaction

#include "../otpch.h"

#include "../database.h"
#include "private_access.h"

#include <boost/test/unit_test.hpp>
#include <future>

struct Handle
{
	using type = tfs::detail::Mysql_ptr Database::*;
	friend type access(Handle);
};
template struct PrivateAccess<Handle, &Database::handle>;

struct Lock
{
	using type = std::recursive_mutex Database::*;
	friend type access(Lock);
};
template struct PrivateAccess<Lock, &Database::databaseLock>;

struct RetryQueries
{
	using type = bool Database::*;
	friend type access(RetryQueries);
};
template struct PrivateAccess<RetryQueries, &Database::retryQueries>;

namespace {

/// A database without a connection: START TRANSACTION fails.
struct Disconnected
{
	Disconnected()
	{
		(db.*access(Handle{})).reset(mysql_init(nullptr));
		lock.lock();
	}
	~Disconnected() { lock.unlock(); }

	/// What the database logs while a transaction begins, maybe commits, and goes out of scope.
	std::string run(bool commit)
	{
		std::ostringstream captured;
		std::streambuf* original = std::cout.rdbuf(captured.rdbuf());
		{
			DBTransaction transaction;
			db.*access(RetryQueries{}) = false; // do not wait 30 seconds for a connection
			begun = transaction.begin();
			db.*access(RetryQueries{}) = false;
			committed = commit && transaction.commit();
		}
		std::cout.rdbuf(original);
		return captured.str();
	}

	bool isLockedForOthers()
	{
		return std::async(std::launch::async, [this]() {
			       if (lock.try_lock()) {
				       lock.unlock();
				       return false;
			       }
			       return true;
		       }).get();
	}

	Database& db = Database::getInstance();
	std::recursive_mutex& lock = db.*access(Lock{});
	bool begun = true;
	bool committed = false;
};

} // namespace

BOOST_FIXTURE_TEST_CASE(test_a_transaction_that_cannot_start_is_not_rolled_back, Disconnected)
{
	const std::string log = run(false);
	BOOST_TEST(!begun);
	BOOST_TEST(log.find("START TRANSACTION") != std::string::npos);
	BOOST_TEST(log.find("ROLLBACK") == std::string::npos);
	// one unlock too many would have given away the lock the fixture holds
	BOOST_TEST(isLockedForOthers());
}

BOOST_FIXTURE_TEST_CASE(test_a_transaction_that_cannot_start_is_not_committed, Disconnected)
{
	const std::string log = run(true);
	BOOST_TEST(!committed);
	BOOST_TEST(log.find("COMMIT") == std::string::npos);
	BOOST_TEST(isLockedForOthers());
}
