#pragma once

#include <cstdint>
#include <string>

namespace tom::stats
{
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
// Anything else, and a CSF interface of another version, is only logged, and
// CSF skills train no stats this session (D9). Without CustomSkills.dll the
// CSF path is off too.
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
// Advance caller hooks into a trampoline near CustomSkills.dll. Call once, at
// kDataLoaded.
void installCsfSkillHooks();

// Calls of CSF's interface, for the test hooks of the in-game checks
// (TestHooks.h). False, and nothing is called, without CSF's interface.
[[nodiscard]] bool advanceCsfSkill(const std::string& skill, float magnitude);
[[nodiscard]] bool incrementCsfSkill(const std::string& skill, std::uint32_t count);
}
