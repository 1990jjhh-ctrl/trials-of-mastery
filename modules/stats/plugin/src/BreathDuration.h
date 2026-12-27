#pragma once

#include "HookSites.h"

#include <cstddef>
#include <optional>

namespace tom::stats
{
// END's breath duration (ST-11; Stats plan, G7b, S10 result): how long an actor
// can stay under water before it drowns. It counts for every actor the stats
// service has stats for.
//
// Actor::Update writes the seconds of breath left once per frame: under water
// what is left minus the frame's time, otherwise the full breath. The hook sits
// at that write and scales the frame's time only. So a change of END counts at
// once, a refill stays the game's, and an actor whose breath the game does not
// count, by Waterbreathing or its race, is left alone. The seconds stay in the
// game's own range, which matters since the save stores them.
//
// Threads: the hook runs on the thread that updates the actor, the main loop's
// for the player and workers for NPCs, and takes the breath duration at once
// through withService() (Service.h). The first actor with stats under water on
// each thread is logged with the thread; the later ones are not.

// What one update did to the breath of an actor, for the test hooks
// (TestHooks.h).
struct BreathUpdate
{
	float                 before = 0.0F;   // the seconds left before it
	float                 game = 0.0F;     // what the game would have written
	float                 written = 0.0F;  // what the hook wrote
	std::optional<double> factor;          // nullopt: not falling, or the actor has no stats
};

// The trampoline memory the hook takes: a stub and a jump for the replaced
// call.
inline constexpr std::size_t kBreathDurationTrampolineSize = kStubSize + kNearCallJumpSize;

// Finds and checks the call, then patches it. If it is not as expected or
// cannot be written, every actor has the game's breath this session, which is
// only logged (D9). So it is without a stats service. Call once, at
// kDataLoaded, after the service is built.
void installBreathDuration(const AddressLookup& ids);
}
