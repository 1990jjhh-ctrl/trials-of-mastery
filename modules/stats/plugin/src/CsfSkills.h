#pragma once

#include <cstdint>
#include <string>

namespace tom::stats
{
class AddressLookup;

// Skill level-up training for Custom Skills Framework (CSF) skills (ST-14,
// ST-16; Stats plan, assumption 9, G4, S7 result), for CSF 3.2.0 only.
//
// CSF sends one SkillIncreaseEvent per call of its Skill::Advance, however
// many levels the call crossed, and the event names only the skill. So the
// five direct calls of Advance in CustomSkills.dll are hooked: each records
// the skill's level before the call, and the event's sink trains each level
// after it up to the level now. A level set without skill XP, by the console
// or another mod writing the skill's level global, runs no Advance and trains
// nothing (ST-16). An event outside a hooked call trains nothing and is
// logged.
//
// The hooks are written only when Advance and its callers sit where CSF 3.2.0
// has them, and the code reads the level global where 3.2.0's Skill holds it.
// Anything else, a CSF interface of another version, and a hook that cannot be
// written are only logged, and CSF skills train no stats this session (D9).
// The five calls count as one hook: if one cannot be written, the others only
// call Advance, and the sink says nothing. Without CustomSkills.dll the CSF
// path is off too.
//
// The learning bonus and the skill XP modifiers of CSF skills (ST-12, ST-17;
// G6, SkillXp.h) use a hook of Advance's perk entry call, which multiplies the
// XP of a use after CSF's perks. The Advance call hooks tell it a use from a
// whole level; XP from an Advance call that is not hooked gets no factor. It
// needs all of those hooks, or the factor would depend on the caller, but not
// CSF's interface, and it can fail on its own: then it is only logged, and the
// training stays on. A CSF skill without a key
// (csf_skills.h) gets the learning bonus, but can have no modifiers.
//
// Threads: the hooks and the sink run on the thread that advances the skill
// (in the S7 run, the one of the call through CSF's interface), the sink
// inside the hooked call. Each logs its thread; the AvDeltas are applied on
// it after withService() returned (SkillTraining.h).

// Listens for CSF's interface message, which CSF sends at its kDataLoaded,
// and registers the sink of CSF's SkillIncreaseEvent. Call once, at
// kPostLoad, when every SKSE plugin is loaded.
void registerCsfListener();

// Checks CSF's code, reads the skill keys from CSF's configs and writes the
// Advance caller hooks and the perk entry hook into a trampoline near
// CustomSkills.dll. Call once, at kDataLoaded, after the service is built.
void installCsfSkillHooks(const AddressLookup& ids);

// Calls of CSF's interface, for the test hooks of the in-game checks
// (TestHooks.h). False, and nothing is called, without CSF's interface.
[[nodiscard]] bool advanceCsfSkill(const std::string& skill, float magnitude);
[[nodiscard]] bool incrementCsfSkill(const std::string& skill, std::uint32_t count);
}
