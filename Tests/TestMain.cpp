// Runs every TEST(...) in the test files and prints PASS / FAIL for each.
//
//   ThrdMngTests.exe            run everything
//   ThrdMngTests.exe Event      run only tests whose "Suite.Name" contains "Event"
//
// Exit code: 0 = all passed, 1 = something failed, 3 = a test hung (deadlock) and the run was aborted.

#include "TestFramework.h"

#include <cstdlib>
#include <exception>
#include <future>
#include <iostream>

namespace {
	// If one test takes longer than this, it's almost surely stuck (deadlock / a join that never ends).
	// A stuck thread can't be killed safely, so we print what happened and end the whole run.
	constexpr auto kTestTimeout = std::chrono::seconds(20);

	void RunOne(const test::TestCase& tc)
	{
		try
		{
			tc.fn();
		}
		catch (const test::RequireFailed&)
		{
			// already recorded by REQUIRE
		}
		catch (const std::exception& e)
		{
			test::Fail("TestMain.cpp", __LINE__, std::string("threw an exception: ") + e.what());
		}
		catch (...)
		{
			test::Fail("TestMain.cpp", __LINE__, "threw an unknown exception");
		}
	}
}

int main(int argc, char** argv)
{
	std::string filter = argc > 1 ? argv[1] : "";
	int passed = 0, failed = 0;

	for (const auto& tc : test::Registry())
	{
		std::string full = std::string(tc.suite) + "." + tc.name;
		if (!filter.empty() && full.find(filter) == std::string::npos)
			continue;

		{
			std::lock_guard g(test::g_mtx);
			test::g_failures.clear();
			test::g_notes.clear();
		}

		auto start = std::chrono::steady_clock::now();

		// Run the test on its own thread so we can notice if it hangs.
		std::promise<void> done;
		auto finished = done.get_future();
		std::thread runner([&] { RunOne(tc); done.set_value(); });

		if (finished.wait_for(kTestTimeout) == std::future_status::timeout)
		{
			std::cout << "[ HANG ] " << full << "  (still running after "
				<< kTestTimeout.count() << "s - probably a deadlock)\n"
				<< "Aborting the run.\n";
			std::cout.flush();
			std::_Exit(3);
		}
		runner.join();

		auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();

		std::lock_guard g(test::g_mtx);
		bool ok = test::g_failures.empty();
		std::cout << (ok ? "[ PASS ] " : "[ FAIL ] ") << full << "  (" << ms << " ms)\n";
		for (const auto& f : test::g_failures) std::cout << "         x " << f << "\n";
		for (const auto& n : test::g_notes)    std::cout << "         i " << n << "\n";
		(ok ? passed : failed)++;
	}

	std::cout << "\n" << passed << " passed, " << failed << " failed\n";
	return failed == 0 ? 0 : 1;
}
