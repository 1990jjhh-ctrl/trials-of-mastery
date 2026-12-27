#pragma once

// The effect math of ST-10 to ST-13a. The game layer applies the results.

#include "tom/stats/core/actor_stats.h"
#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/curve.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace tom::stats
{

// What an actor-value effect adds to its actor value: curve(x) - curve(0) with
// x = effective - defaultBase (ST-10), so a new character without adjustments
// gets 0. defaultBase is the default base last applied to the stat (Stats
// plan, assumption 12). Follows IEEE arithmetic like evaluate(); the result
// can be infinite or NaN.
[[nodiscard]] double avContribution(const Curve& curve, double effective, double defaultBase);

// The last contribution of one actor to each actor value (ST-10), as stored in
// the save. An actor value without an entry has a contribution of 0.
struct ContributionLedger
{
	std::map<std::string, double> contributions;  // actor value name -> contribution

	bool operator==(const ContributionLedger&) const = default;
};

// The change to add to an actor value's permanent modifier.
struct AvDelta
{
	std::string actorValue;
	double      delta = 0.0;

	bool operator==(const AvDelta&) const = default;
};

// Sums the actor-value effects of every stat in the table per actor value,
// stores the sums in the ledger and returns the difference to the stored ones,
// by actor value name. An actor value whose sum did not change gets no delta;
// one that no effect targets any more gets its stored contribution taken off.
// A sum that is not finite is not applied: its actor value keeps the stored
// contribution and gets no delta.
//
// Every stat in `stats` counts, so the caller (C7) passes the active stats
// only: dormant stats have no effects (Stats plan, assumption 8).
[[nodiscard]] std::vector<AvDelta> updateContributions(ContributionLedger& ledger, const ActorStats& actor,
	const StatsTable& stats);

// Where a hit's damage goes under END's damage redirection (ST-11).
struct RedirectSplit
{
	double fromPool = 0.0;  // taken from Stamina or Magicka
	double toHealth = 0.0;

	bool operator==(const RedirectSplit&) const = default;
};

// Redirects damage * share into the pool; what the pool cannot hold goes to
// Health with the rest. A share outside [0, 1] is clamped to it, a pool that
// is not positive counts as empty, and damage that is not positive is not
// redirected.
[[nodiscard]] RedirectSplit splitDamage(double damage, double share, double poolAvailable);

// The value of a named effect for an actor, summed over all stats in the table
// that list it (ST-9): curve(effective) for an absolute input and, like an
// actor-value effect, avContribution() from the stat's default base for a
// relative one. Follows IEEE arithmetic like evaluate(). As for
// updateContributions, the caller passes the active stats only.
[[nodiscard]] double namedEffectValue(const ActorStats& actor, const StatsTable& stats, NamedEffect effect);

// The share of damage taken that goes into a pool (ST-11), for splitDamage.
[[nodiscard]] double damageRedirectionShare(const ActorStats& actor, const StatsTable& stats);

// END's fall damage mitigation and breath duration, in the units of ST-11.
[[nodiscard]] double fallDamageMitigation(const ActorStats& actor, const StatsTable& stats);
[[nodiscard]] double breathDuration(const ActorStats& actor, const StatsTable& stats);

// The lowest factor on the time an actor can hold its breath, whatever curve
// the stats file sets: 2 s of the 20 s the game gives.
inline constexpr double kMinBreathFactor = 0.1;

// The factor that a breath duration gives on that time: 1 + duration, at least
// kMinBreathFactor. A duration that is not a number gives 1.
[[nodiscard]] double breathFactor(double duration);

// The seconds of breath left after a frame in which the game took them from
// `before` to `after`. While they fall, the frame's time counts divided by the
// factor, down to 0; seconds that stay or are refilled are the game's.
[[nodiscard]] double breathLeft(double before, double after, double factor);

// What fall damage is multiplied by for a mitigation (ST-11): 1 - mitigation,
// so more than 1 for a negative one, but never below 0. A mitigation that is
// not a finite number counts as 0.
[[nodiscard]] double fallDamageFactor(double mitigation);

// The range within which sneaking NPCs are revealed to the player (ST-13a).
// Its unit is open (OQ-12); the default entry's "_todo" in the stats file names
// the one it assumes.
[[nodiscard]] double sneakRevealRange(const ActorStats& actor, const StatsTable& stats);

// The limits of the stat bonus to skill XP (ST-12): -100 % and +200 %.
inline constexpr double kLearningBonusFloor = -1.0;
inline constexpr double kLearningBonusCap = 2.0;

// The stat bonus to skill XP as a fraction (1 is +100 %): the LearningSpeed
// effect, clamped to [kLearningBonusFloor, kLearningBonusCap] (ST-12). A sum
// that is not a number gives 0. Bonuses from outside the module are not
// part of it.
[[nodiscard]] double learningBonus(const ActorStats& actor, const StatsTable& stats);

// The two crit chances of ST-13.
enum class CritKind
{
	Physical,  // NamedEffect::CritChancePhysical
	Magic,     // NamedEffect::CritChanceMagic
};

// The crit effect of that kind, from every stat that lists it (ST-13).
[[nodiscard]] double baseCritChance(const ActorStats& actor, const StatsTable& stats, CritKind kind);

// The factor of a magic crit on the effect's Health damage (ST-13): the highest
// critMultiplier of the stats' effects, or 1 when none sets one. As for
// updateContributions, the caller passes the active stats only.
[[nodiscard]] double spellCritMultiplier(const StatsTable& stats);

// A shift of the crit chance that another module registers (ST-13), e.g. the
// luck module from LUC (LU-7). It gets the actor, the kind and the current
// base crit chance and returns the amount to add.
using CritShift = std::function<double(const ActorStats& actor, CritKind kind, double baseChance)>;

// A term of the crit chance that is not a finite number, so it counts as 0.
struct IgnoredCritTerm
{
	std::string owner;  // of the shift; empty for the base crit chance
	double      value = 0.0;
};

// What the module adds to the crit chance and takes off it, in percent
// (ST-13): the sums of the positive and of the negative terms among the base
// crit chance and the shifts. Neither is negative. A sum of finite terms can
// still be infinite.
struct CritParts
{
	double bonus = 0.0;
	double penalty = 0.0;
	// The terms left out, for the log; empty, and so free, in the normal case.
	std::vector<IgnoredCritTerm> ignored{};
};

// The crit shifts, one per owner key (ST-13, ST-26).
class CritShiftRegistry
{
public:
	// Sets or replaces the owner's shift. Returns false, and changes nothing,
	// for an empty owner or an empty function.
	[[nodiscard]] bool set(const std::string& owner, CritShift shift);

	// Does nothing for an owner without a shift.
	void remove(const std::string& owner);

	// The sum of all shifts, each called with the same base chance.
	[[nodiscard]] double sum(const ActorStats& actor, CritKind kind, double baseChance) const;

	// The shifts split into bonus and penalty, each called with the same base
	// chance, which is not part of the result.
	[[nodiscard]] CritParts parts(const ActorStats& actor, CritKind kind, double baseChance) const;

private:
	std::map<std::string, CritShift, std::less<>> shifts_;
};

// baseCritChance plus the sum of the registered shifts (ST-13).
[[nodiscard]] double critChance(const ActorStats& actor, const StatsTable& stats, const CritShiftRegistry& shifts,
	CritKind kind);

// The same terms split into bonus and penalty. The shifts get the base crit
// chance as it counts: 0 when it is not finite, so a shift that scales it
// stays finite.
[[nodiscard]] CritParts critParts(const ActorStats& actor, const StatsTable& stats, const CritShiftRegistry& shifts,
	CritKind kind);

// What a weapon scales its crit chance by (ST-13): its crit chance multiplier
// (CRDT % Mult), or 1 when that is negative, as the game reads it.
[[nodiscard]] double weaponCritScale(double percentMultiplier);

// The game's chance, in percent, from which on an attack is a sure crit.
inline constexpr double kSureCrit = 100.0;

// The total crit chance of an attack in percent (ST-13), from the one the game
// computed without the module, 0 for a spell. A sure crit stays as it is.
// Otherwise the bonus comes first, up to the cap or the game's own higher
// chance, then the penalty comes off, down to 0. Both are scaled by the
// weapon's crit scale, 1 for a spell. The result is finite unless the game's
// chance is infinite; one that is not a number counts as 0.
[[nodiscard]] double totalCritChance(double game, const CritParts& parts, double weaponScale, double cap);

}
