#pragma once

#include "HookSites.h"

#include <cstddef>
#include <optional>

namespace tom::stats
{
// END's fall damage mitigation (ST-11; Stats plan, G7a, S10 result): the damage
// an actor takes from a fall, less its mitigation, or more below the default
// base of END. It counts for every actor the stats service has stats for.
//
// The hook sits where the game computes the damage of a fall, for a landing and
// for a ragdoll alike: after the perks that change it (Cushioned) and before
// the difficulty multiplier.
//
// Threads: the hook runs on the thread that computes the fall and takes the
// mitigation at once through withService() (Service.h). The first fall of an
// actor with stats on each thread is logged with the thread; the later ones are
// not.

// What the hook did with one fall, for the test hooks (TestHooks.h).
struct MitigatedFall
{
	std::optional<double> mitigation;  // nullopt: the actor has no stats
	double                factor = 1.0;
	float                 formula = 0.0F;  // the damage before the perks
	float                 perks = 0.0F;    // after them
	float                 damage = 0.0F;   // after the mitigation
};

// The trampoline memory the hook takes: a jump for the replaced call.
inline constexpr std::size_t kFallDamageTrampolineSize = kNearCallJumpSize;

// Finds and checks the call, then patches it. If it is not as expected or
// cannot be written, falls keep the game's damage this session, which is only
// logged (D9). So it is without a stats service. Call once, at kDataLoaded,
// after the service is built.
void installFallDamage(const AddressLookup& ids);
}
