#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
class AddressLookup;

// Skill level-up training (ST-14, ST-16, ST-17; Stats plan, G4): each level a
// skill reaches gives the player's stats XP equal to the level, split by the
// skills table. The vanilla skills' sink is here, the Custom Skills Framework
// skills' one in CsfSkills.h.

// The vanilla skill's name in the skills table (ST-27), or nullopt for an
// actor value that is not a skill. The core lists the names in the order of
// the actor values, from OneHanded on (tables.h); the game's own names differ
// for two of them (Marksman, Speechcraft).
[[nodiscard]] std::optional<std::string> vanillaSkillKey(RE::ActorValue skill);

// Trains the player's stats for the skill reaching each of `levels`, in
// order, through StatsService::trainSkillLevelUp(); `skill` is its key in the
// skills table. Logs the split of each level and the thread, then applies the
// AvDeltas on this thread after withService() returned (AvApplier.h), so
// none while the save's STAT record is kept. `cause` names the event in the
// log. Without a stats service it only logs.
void trainSkillLevels(std::string_view cause, const std::string& skill, const std::vector<std::int32_t>& levels);

// Registers the sink of the vanilla skills' SkillIncrease::Event, which the
// game sends once per level, also above 100 (Stats plan, S7 result). The
// level reached is the skill's base actor value: the level the event leaves
// in PlayerSkills did not change in the S7 run. If the event cannot be
// reached, that is only logged, and vanilla skills train no stats this session
// (D9). Call once, at kDataLoaded.
void registerSkillIncreaseSink(const AddressLookup& ids);
}
