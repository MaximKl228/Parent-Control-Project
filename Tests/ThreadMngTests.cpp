// Tests for ThrdMng::ThreadMng: the manager with real threads.
//
// Rule used everywhere: anything a submitted thread touches by reference (counters, flags)
// is declared BEFORE the ThreadMng. Locals are destroyed in reverse order, so the manager
// (and all its threads) is gone before those variables are.

#include "TestFramework.h"
#include "TestHelpers.h"

#include <future>

using namespace std::chrono_literals;
using ThrdMng::Event;
using ThrdMng::ThreadMng;

// ---------------------------------------------------------------- compile-time tests
// These don't run. If one is false, the project simply won't compile.

static_assert(std::is_default_constructible_v<ThreadMng>, "ThreadMng() should exist");
static_assert(!std::is_copy_constructible_v<ThreadMng>, "ThreadMng must not be copyable");
static_assert(!std::is_copy_assignable_v<ThreadMng>, "ThreadMng must not be copy-assignable");
static_assert(!std::is_move_constructible_v<ThreadMng>, "ThreadMng must not be movable");
static_assert(!std::is_move_assignable_v<ThreadMng>, "ThreadMng must not be move-assignable");
static_assert(!std::is_copy_constructible_v<Event>, "Event holds a mutex, it can't be copied");

namespace {

	// Asks the manager for an Event and waits for the answer.
	// Commands run in order, so once this returns, every command posted before it has run too.
	std::shared_ptr<Event> GetEventAndWait(ThreadMng& m, const std::string& name)
	{
		std::atomic<bool> ready = false;
		std::shared_ptr<Event> out = std::make_shared<Event>("placeholder", false);   // must get overwritten
		m.GetEvent(name, ready, out);
		REQUIRE(test::WaitUntil([&] { return ready.load(); }));
		return out;
	}

	// Waits until the manager has run every command posted so far.
	void Sync(ThreadMng& m) { GetEventAndWait(m, "__sync__"); }

	void IdleUntilStopped(std::stop_token st)
	{
		while (!st.stop_requested())
			std::this_thread::sleep_for(1ms);
	}

	void LoopUntilStopped(std::stop_token st, std::atomic<bool>* running, std::atomic<bool>* exited)
	{
		*running = true;
		while (!st.stop_requested())
			std::this_thread::sleep_for(1ms);
		*exited = true;
	}

	struct Counter
	{
		std::atomic<int> value = 0;
		void Add(int k) { value += k; }
	};
}

// ---------------------------------------------------------------- creating / destroying

TEST(ThreadMng, CreateAndDestroy_WithNothingSubmitted)
{
	{
		ThreadMng m;
	}
	CHECK(true);   // the real check: the destructor didn't hang (the runner catches hangs)
}

TEST(ThreadMng, Destructor_StopsAndJoinsEveryThread)
{
	std::atomic<int> started = 0;
	std::atomic<int> exited = 0;
	{
		ThreadMng m;
		for (int i = 0; i < 5; ++i)
		{
			m.Submit("worker" + std::to_string(i), [&](std::stop_token st)
				{
					++started;
					while (!st.stop_requested()) std::this_thread::sleep_for(1ms);
					++exited;
				});
		}
		REQUIRE(test::WaitUntil([&] { return started.load() == 5; }));
		CHECK_EQ(exited.load(), 0);
	}   // ~ThreadMng here
	CHECK_EQ(exited.load(), 5);   // every thread finished BEFORE the destructor returned
}

TEST(ThreadMng, Destructor_WithCommandsStillQueued_DoesNotHang)
{
	std::atomic<int> ran = 0;
	{
		ThreadMng m;
		for (int i = 0; i < 50; ++i)
			m.Submit("quick" + std::to_string(i), [&ran] { ++ran; });
	}   // destroy right away, some commands may still be in the queue
	test::Note(std::to_string(ran.load()) + " of 50 queued Submits ran before shutdown (the rest are dropped)");
	CHECK(ran.load() <= 50);
}

// ---------------------------------------------------------------- Submit

TEST(ThreadMng, Submit_LambdaWithArgs_Runs)
{
	std::atomic<int> got = 0;
	ThreadMng m;
	m.Submit("add", [&got](int a, int b) { got = a + b; }, 2, 3);
	CHECK(test::WaitUntil([&] { return got.load() == 5; }));
}

TEST(ThreadMng, Submit_FreeFunctionWithStopToken_GetsTheToken)
{
	std::atomic<bool> running = false, exited = false;
	ThreadMng m;
	m.Submit("loop", LoopUntilStopped, &running, &exited);

	REQUIRE(test::WaitUntil([&] { return running.load(); }));
	m.Stop("loop");
	CHECK(test::WaitUntil([&] { return exited.load(); }));   // only exits if it got a real stop_token
}

TEST(ThreadMng, Submit_MemberFunction_Runs)
{
	Counter c;
	ThreadMng m;
	m.Submit("member", &Counter::Add, &c, 7);
	CHECK(test::WaitUntil([&] { return c.value.load() == 7; }));
}

TEST(ThreadMng, Submit_CopiesArgumentsAtCallTime)
{
	std::promise<std::string> received;
	auto future = received.get_future();
	ThreadMng m;

	std::string text = "hello";
	m.Submit("copy", [&received](std::string s) { received.set_value(s); }, text);
	text = "changed";   // changing the original after Submit must not affect the thread

	REQUIRE(future.wait_for(3s) == std::future_status::ready);
	CHECK_EQ(future.get(), std::string("hello"));
}

TEST(ThreadMng, Submit_DuplicateName_KeepsFirstThread)
{
	ThreadMng m;
	auto first = std::make_shared<Event>("first", false);
	auto second = std::make_shared<Event>("second", false);

	m.SubmitEvent("dup", first, IdleUntilStopped);
	m.SubmitEvent("dup", second, IdleUntilStopped);

	CHECK(GetEventAndWait(m, "dup") == first);
}

// ---------------------------------------------------------------- Stop

TEST(ThreadMng, Stop_JoinsThreadBeforeNextCommandRuns)
{
	std::atomic<bool> exited = false;
	ThreadMng m;
	m.Submit("slow", [&exited](std::stop_token st)
		{
			while (!st.stop_requested()) std::this_thread::sleep_for(1ms);
			std::this_thread::sleep_for(50ms);   // takes a while to shut down
			exited = true;
		});

	m.Stop("slow");
	Sync(m);   // Stop's erase() joins, so by the time the next command runs the thread is done
	CHECK(exited.load());
}

TEST(ThreadMng, Stop_UnknownName_DoesNothing)
{
	ThreadMng m;
	m.Stop("nobody");
	Sync(m);   // manager still answers
	CHECK(true);
}

// ---------------------------------------------------------------- _DTCH (detach)

TEST(ThreadMng, Detach_ThreadKeepsRunningAfterStop)
{
	// A detached thread can't be stopped or joined by anyone, so it uses its own flags.
	// They're shared_ptrs so they stay alive even if the thread outlives this test.
	auto alive = std::make_shared<std::atomic<bool>>(false);
	auto finish = std::make_shared<std::atomic<bool>>(false);
	auto ended = std::make_shared<std::atomic<bool>>(false);

	ThreadMng m;
	m.Submit("det", [alive, finish, ended]
		{
			*alive = true;
			while (!*finish) std::this_thread::sleep_for(1ms);
			*ended = true;
		});
	REQUIRE(test::WaitUntil([&] { return alive->load(); }));

	m._DTCH("det");
	m.Stop("det");   // entry is still there, but its jthread is empty now
	Sync(m);
	CHECK(!ended->load());   // Stop didn't stop it: it's detached

	*finish = true;
	CHECK(test::WaitUntil([&] { return ended->load(); }));
}

TEST(ThreadMng, Detach_UnknownName_DoesNothing)
{
	ThreadMng m;
	m._DTCH("nobody");
	Sync(m);
	CHECK(true);
}

// ---------------------------------------------------------------- GetEvent

TEST(ThreadMng, GetEvent_ReturnsTheEventGivenToSubmitEvent)
{
	ThreadMng m;
	auto ev = std::make_shared<Event>("cam", false);
	m.SubmitEvent("cam", ev, IdleUntilStopped);
	CHECK(GetEventAndWait(m, "cam") == ev);
}

TEST(ThreadMng, GetEvent_UnknownName_GivesNullptr)
{
	ThreadMng m;
	CHECK(GetEventAndWait(m, "nobody") == nullptr);
}

TEST(ThreadMng, GetEvent_ThreadWithoutEvent_GivesNullptr)
{
	ThreadMng m;
	m.Submit("plain", IdleUntilStopped);
	CHECK(GetEventAndWait(m, "plain") == nullptr);
}

// ---------------------------------------------------------------- ThrowEvent

TEST(ThreadMng, ThrowEvent_WakesThreadWaitingOnItsEvent)
{
	std::atomic<uint32_t> got = 0;
	ThreadMng m;
	auto ev = std::make_shared<Event>("cam", false);

	m.SubmitEvent("cam", ev, [ev, &got](std::stop_token st) { got = test::WaitBits(*ev, ThrdMng::_FIRED, st); });
	m.ThrowEvent("cam", ThrdMng::_FIRED);

	CHECK(test::WaitUntil([&] { return got.load() != 0; }));
	CHECK_EQ(got.load(), static_cast<uint32_t>(ThrdMng::_FIRED));
}

TEST(ThreadMng, ThrowEvent_UnknownOrEventlessThread_DoesNothing)
{
	ThreadMng m;
	m.Submit("plain", IdleUntilStopped);
	m.ThrowEvent("nobody", ThrdMng::_FIRED);
	m.ThrowEvent("plain", ThrdMng::_FIRED);   // thread exists but has no Event
	Sync(m);
	CHECK(true);
}

// ---------------------------------------------------------------- _ResetManual

TEST(ThreadMng, ResetManual_UnknownOrEventlessThread_DoesNothing)
{
	ThreadMng m;
	m.Submit("plain", IdleUntilStopped);
	m._ResetManual("nobody", ThrdMng::_FIRED);
	m._ResetManual("plain", ThrdMng::_FIRED);
	Sync(m);
	CHECK(true);
}

// ---------------------------------------------------------------- stress

TEST(ThreadMng, ManyThreadsSubmittingAtOnce)
{
	// 4 threads each Submit 25 tasks at the same time -> 100 tasks must all run.
	std::atomic<int> ran = 0;
	ThreadMng m;
	{
		std::vector<std::jthread> producers;
		for (int p = 0; p < 4; ++p)
			producers.emplace_back([&m, &ran, p]
				{
					for (int i = 0; i < 25; ++i)
						m.Submit("p" + std::to_string(p) + "_" + std::to_string(i), [&ran] { ++ran; });
				});
	}
	CHECK(test::WaitUntil([&] { return ran.load() == 100; }, 10s));
	CHECK_EQ(ran.load(), 100);
}

TEST(ThreadMng, ManyThreadsThrowingTheSameEvent)
{
	// 4 threads each throw _FIRED 100 times at one listener.
	// Nothing should crash or hang. The listener wakes at least once, at most 400 times.
	std::atomic<int> wakes = 0;
	ThreadMng m;
	auto ev = std::make_shared<Event>("listener", false);

	m.SubmitEvent("listener", ev, [ev, &wakes](std::stop_token st)
		{
			while (test::WaitBits(*ev, ThrdMng::_FIRED, st) != 0)
				++wakes;
		});

	{
		std::vector<std::jthread> throwers;
		for (int t = 0; t < 4; ++t)
			throwers.emplace_back([&m] { for (int i = 0; i < 100; ++i) m.ThrowEvent("listener", ThrdMng::_FIRED); });
	}
	Sync(m);

	CHECK(test::WaitUntil([&] { return wakes.load() >= 1; }));
	CHECK(wakes.load() <= 400);
	test::Note("400 throws -> listener woke " + std::to_string(wakes.load()) + " times (same bit merges)");
}
