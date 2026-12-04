// Unit tests for ThrdMng::Event: one Event, no ThreadMng.
//
// Every Wait() call here runs on a helper thread, so if Wait gets stuck the test
// doesn't hang: we stop the helper with its stop_token after a short time.

#include "TestFramework.h"
#include "TestHelpers.h"

using namespace std::chrono_literals;
using ThrdMng::Event;

namespace {

	struct WaitResult
	{
		bool returnedOnItsOwn;  // true = Wait returned by itself, false = it was still sleeping after `give`
		uint32_t value;         // what Wait returned (0 if we had to stop it)
	};

	// Calls ev.Wait(mask) on another thread and gives it `give` time to return.
	// If it's still sleeping after that, it's stopped through its stop_token.
	WaitResult WaitOnOtherThread(Event& ev, uint32_t mask, std::chrono::milliseconds give = 200ms)
	{
		std::atomic<bool> returned = false;
		std::atomic<uint32_t> value = 0;

		std::jthread waiter([&](std::stop_token st)
			{
				value = test::WaitBits(ev, mask, st);
				returned = true;
			});

		bool onItsOwn = test::WaitUntil([&] { return returned.load(); }, give);
		waiter.request_stop();
		waiter.join();
		return { onItsOwn, value.load() };
	}

	constexpr uint32_t BIT0 = 1u << 0;   // == ThrdMng::_FIRED
	constexpr uint32_t BIT1 = 1u << 1;
	constexpr uint32_t BIT2 = 1u << 2;
	constexpr uint32_t BIT3 = 1u << 3;
}

// ---------------------------------------------------------------- basic signal / wait

TEST(Event, SignalBeforeWait_IsNotLost)
{
	Event ev("t", false);
	ev._Signal(BIT0);

	auto r = WaitOnOtherThread(ev, BIT0);
	CHECK(r.returnedOnItsOwn);
	CHECK_EQ(r.value, BIT0);
}

TEST(Event, SignalFromAnotherThread_WakesSleepingWait)
{
	Event ev("t", false);
	std::atomic<bool> returned = false;
	std::atomic<uint32_t> value = 0;

	std::jthread waiter([&](std::stop_token st)
		{
			value = test::WaitBits(ev, BIT0, st);
			returned = true;
		});

	std::this_thread::sleep_for(50ms);   // let it fall asleep
	CHECK(!returned);                    // nothing was signaled yet, so it should still be sleeping

	ev._Signal(BIT0);
	CHECK(test::WaitUntil([&] { return returned.load(); }));
	CHECK_EQ(value.load(), BIT0);
}

TEST(Event, NothingSignaled_WaitSleeps)
{
	Event ev("t", false);
	auto r = WaitOnOtherThread(ev, BIT0);
	CHECK(!r.returnedOnItsOwn);
}

TEST(Event, StopRequest_WakesWaitAndReturnsZero)
{
	Event ev("t", false);
	std::atomic<bool> returned = false;
	std::atomic<uint32_t> value = 123;

	std::jthread waiter([&](std::stop_token st)
		{
			value = test::WaitBits(ev, BIT0, st);
			returned = true;
		});

	std::this_thread::sleep_for(50ms);
	waiter.request_stop();
	CHECK(test::WaitUntil([&] { return returned.load(); }));
	CHECK_EQ(value.load(), 0u);
}

// ---------------------------------------------------------------- normal (auto) bits

TEST(Event, NormalBit_IsClearedByWait)
{
	Event ev("t", false);
	ev._Signal(BIT0);

	auto first = WaitOnOtherThread(ev, BIT0);
	CHECK_EQ(first.value, BIT0);

	auto second = WaitOnOtherThread(ev, BIT0);   // nobody signaled again
	CHECK(!second.returnedOnItsOwn);
}

TEST(Event, SameBitSignaledThreeTimes_IsSeenOnce)
{
	// Bits remember THAT something happened, not HOW MANY times.
	Event ev("t", false);
	ev._Signal(BIT0);
	ev._Signal(BIT0);
	ev._Signal(BIT0);

	auto first = WaitOnOtherThread(ev, BIT0);
	CHECK_EQ(first.value, BIT0);

	auto second = WaitOnOtherThread(ev, BIT0);
	CHECK(!second.returnedOnItsOwn);
}

TEST(Event, ReturnsOnlyBitsInMask)
{
	Event ev("t", false);
	ev._Signal(BIT0 | BIT1);

	auto r = WaitOnOtherThread(ev, BIT0);
	CHECK_EQ(r.value, BIT0);
}

TEST(Event, BitOutsideMask_DoesNotWakeWait)
{
	// The thread asked for BIT0 only. Someone fires BIT1. Wait should keep sleeping.
	Event ev("t", false);
	ev._Signal(BIT1);

	auto r = WaitOnOtherThread(ev, BIT0);
	CHECK(!r.returnedOnItsOwn);
}

// ---------------------------------------------------------------- manual bits

TEST(Event, ManualBit_StaysAfterWait)
{
	Event ev("t", false);
	ev._SetManual(BIT0);
	ev._Signal(BIT0);

	auto first = WaitOnOtherThread(ev, BIT0);
	CHECK_EQ(first.value, BIT0);

	auto second = WaitOnOtherThread(ev, BIT0);   // still set, so it returns again
	CHECK(second.returnedOnItsOwn);
	CHECK_EQ(second.value, BIT0);
}

TEST(Event, ManualBitNotSignaled_DoesNotWakeWait)
{
	// Marking a bit as manual is a setting. It doesn't mean the event happened.
	Event ev("t", false);
	ev._SetManual(BIT0);

	auto r = WaitOnOtherThread(ev, BIT0);
	CHECK(!r.returnedOnItsOwn);
}

TEST(Event, ManualBitOutsideMask_IsNotReturned)
{
	Event ev("t", false);
	ev._SetManual(BIT1);
	ev._Signal(BIT1);
	ev._Signal(BIT0);

	auto r = WaitOnOtherThread(ev, BIT0);   // asked for BIT0 only
	CHECK_EQ(r.value, BIT0);
}

TEST(Event, ManualReset_MakesBitNormalAgain)
{
	Event ev("t", false);
	ev._SetManual(BIT0);
	ev._manualReset(BIT0);
	ev._Signal(BIT0);

	auto first = WaitOnOtherThread(ev, BIT0);
	CHECK_EQ(first.value, BIT0);

	auto second = WaitOnOtherThread(ev, BIT0);
	CHECK(!second.returnedOnItsOwn);
}

// ---------------------------------------------------------------- stress

TEST(Event, ManyThreadsSignaling_WaiterSeesEveryBit)
{
	// 4 threads each hammer their own bit 1000 times while one thread waits on all 4 bits.
	// Checks that nothing crashes or deadlocks and that every bit gets through at least once.
	Event ev("t", false);
	const uint32_t all = BIT0 | BIT1 | BIT2 | BIT3;
	std::atomic<uint32_t> seen = 0;
	std::atomic<int> wakes = 0;

	std::jthread waiter([&](std::stop_token st)
		{
			while (!st.stop_requested())
			{
				uint32_t got = test::WaitBits(ev, all, st);
				if (got == 0) break;   // stopped
				seen |= got;
				++wakes;
			}
		});

	{
		std::vector<std::jthread> signalers;
		for (uint32_t bit : { BIT0, BIT1, BIT2, BIT3 })
			signalers.emplace_back([&ev, bit] { for (int i = 0; i < 1000; ++i) ev._Signal(bit); });
	}   // all signalers joined here

	CHECK(test::WaitUntil([&] { return seen.load() == all; }));
	CHECK_EQ(seen.load(), all);
	// Every wake has to use up at least one signal. More wakes than signals means
	// Wait returned without anything new being fired (it's not sleeping when it should).
	CHECK(wakes.load() <= 4000);
	test::Note("4000 signals -> waiter woke " + std::to_string(wakes.load()) + " times (signals merge)");
}
