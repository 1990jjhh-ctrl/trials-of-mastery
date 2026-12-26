#pragma once

#include "HookSites.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace tom::stats
{
// END's damage redirection (ST-11; Stats plan, G7, S4 result): a share of the
// Health damage an actor takes from hits comes out of its Stamina, and of that
// from magic out of its Magicka, as far as the pool goes. It counts for every
// actor the stats service has stats for.
//
// The split sits in the game's Actor::DoDamage, where the damage goes to
// Health: after armor, resistances, perks and the difficulty multiplier, once
// per hit and once per tick of an effect. Two more hooks, at the calls of
// DoDamage for hits and for magic effects, mark which kind the damage is of.
// Damage without a mark (falls, drowning, reflected damage, scripts) and
// poison go to Health whole.
//
// Threads: the hooks run on the thread that deals the damage and take the
// share at once through withService() (Service.h). The first split of each kind
// on each thread is logged with the thread; the later ones are not.

enum class DamageKind
{
	Physical,
	Magic,
};

[[nodiscard]] std::string_view damageKindText(DamageKind kind);

// What became of one Health change in DoDamage, for the test hooks
// (TestHooks.h).
struct RedirectedDamage
{
	std::optional<DamageKind> kind;              // nullopt: not marked, so not redirected
	std::optional<double>     share;             // nullopt: no kind, or the actor has no stats
	float                     damage = 0.0F;     // after the difficulty multiplier
	float                     available = 0.0F;  // what the pool held; 0 without a share
	float                     fromPool = 0.0F;
	float                     toHealth = 0.0F;
};

// The trampoline memory the hooks take: a jump for each of the three replaced
// calls and a stub for two of them.
inline constexpr std::size_t kDamageRedirectionTrampolineSize = 3 * kNearCallJumpSize + 2 * kStubSize;

// Finds and checks the three calls, then patches them. If one is not as
// expected or cannot be written, no damage is redirected this session, which is
// only logged (D9). So it is without a stats service. Call once, at
// kDataLoaded, after the service is built.
void installDamageRedirection(const AddressLookup& ids);
}
