#pragma once

#include "HookSites.h"

#include <cstddef>

namespace tom::stats
{
// DEX's crit chance (ST-13; Stats plan, G8, S5 result): what the stats of the
// attacker and the crit shifts of other modules add to its crit chance and
// take off it, under the cap. It counts for every actor the stats service has
// stats for.
//
// The game rolls a crit whenever it computes a hit, which it can do more than
// once per hit. The hook changes the chance right after the last perk entry
// that does, so the crit perks, which set the chance, do not overwrite it. The
// roll and the crit damage stay the game's.
//
// Threads: the hook runs on the thread that computes the hit and takes the
// chance at once through withService() (Service.h). The first attack of an
// actor with stats on each thread is logged with the thread; the later ones
// are not. A term of the chance that is not finite is logged once per session
// and owner.

// The trampoline memory the hook takes: a jump for the replaced call.
inline constexpr std::size_t kCritChanceTrampolineSize = kNearCallJumpSize;

// Finds and checks the call, then patches it. If it is not as expected or
// cannot be written, weapons keep the game's crit chance this session, which
// is only logged (D9). So it is without a stats service. Call once, at
// kDataLoaded, after the service is built.
void installPhysicalCrits(const AddressLookup& ids);
}
