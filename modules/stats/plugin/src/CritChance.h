#pragma once

#include "HookSites.h"

#include <cstddef>
#include <optional>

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
// The game has no spell crits. The hook sits where a new effect gets its
// caster's perks, once per effect: one that takes Health and was cast from a
// hand, by a spell or a staff, rolls there, and a crit multiplies the Health
// damage. What else brings effects (weapon enchantments, poisons, hazards,
// traps) does not roll.
//
// Threads: the hooks run on the thread that computes the hit or adds the
// effect and take the chance at once through withService() (Service.h). The
// first attack of each kind by an actor with stats on each thread is logged
// with the thread; the later ones are not. A term of the chance that is not
// finite is logged once per session, kind and owner.

// The module's parts of a crit chance and its cap, in percent.
struct CritTerms
{
	double bonus = 0.0;
	double penalty = 0.0;
	double cap = 0.0;
};

// What the hooks did with one attack, for the test hooks (TestHooks.h).
struct WeaponCrit
{
	std::optional<CritTerms> terms;        // nullopt: the attacker has no stats
	double                   scale = 1.0;  // the weapon's, of the terms
	float                    game = 0.0F;  // the chance the game computed
	float                    total = 0.0F;
};

enum class SpellOutcome
{
	NoHealthDamage,
	OwnHealth,
	NotFromHand,
	NoStats,
	Rolled,
};

struct SpellCrit
{
	SpellOutcome outcome = SpellOutcome::NoHealthDamage;
	float        before = 0.0F;  // the magnitude after the perks
	// Only for Rolled. It is a crit if the roll is below the chance.
	CritTerms terms{};
	double    chance = 0.0;
	double    roll = 0.0;
	double    multiplier = 1.0;
};

// The trampoline memory the hooks take: a jump for the replaced call.
inline constexpr std::size_t kCritChanceTrampolineSize = kNearCallJumpSize;

// Finds and checks the call, then patches it. If it is not as expected or
// cannot be written, weapons keep the game's crit chance this session, which
// is only logged (D9). So it is without a stats service. Call once, at
// kDataLoaded, after the service is built.
void installPhysicalCrits(const AddressLookup& ids);

// The same for the virtual functions that apply the perks to a new effect: if
// one is not the game's, as after another plugin replaced it, or cannot be
// replaced, spells do not crit this session.
void installSpellCrits(const AddressLookup& ids);
}
