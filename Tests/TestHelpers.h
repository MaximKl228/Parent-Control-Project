#pragma once
// Helpers shared by the test files.
//
// If you change what Event::Wait returns, this is the ONLY place the tests need updating:
// WaitBits() turns whatever Wait returns into one bitmask of "the bits this Wait reported".

#include "ThrdMng.h"

#include <utility>

namespace test {

	// Wait() returns {firedNonManual, firedManual}. The tests only care about
	// which bits were reported at all, so the two halves are OR-ed together.
	inline uint32_t ToBits(std::pair<uint32_t, uint32_t> r) { return r.first | r.second; }

	inline uint32_t WaitBits(ThrdMng::Event& ev, uint32_t mask, std::stop_token st)
	{
		return ToBits(ev.Wait(mask, st));
	}
}
