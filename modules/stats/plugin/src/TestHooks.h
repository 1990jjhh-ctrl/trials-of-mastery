#pragma once

#include "SkillXp.h"

#include "tom/stats/core/skill_xp.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace RE
{
class Actor;
}

namespace tom::stats
{
// Hooks for the in-game checks (modules/stats/tests/ingame/G2.md to G6.md). Only a
// test build has them (CMake option TOM_STATS_TEST_HOOKS, TestHooks.cpp); in
// every other build they do nothing (NoTestHooks.cpp).

// Logs that this is a test build. Call once, at plugin load.
void testLogBuild();

// After a load: if the file kTestChangeFile names exists in the game folder,
// sets a fixed, known change on the player through the service, where the
// API (A1) will later make one. Then logs the player as testLogPlayer() does.
void testAfterLoad();

// Logs everything the service holds for the player, its contributions
// included, with `when` in each line.
void testLogPlayer(std::string_view when);

// The version a save gives the STAT record it writes from the service:
// kStatsRecordVersion, or one more while the file kTestNewerFile names exists,
// so the next load sees a record of a newer build.
[[nodiscard]] std::uint32_t testStatsRecordVersion();

// Logs the actor's Health, Magicka and Stamina as the game holds them: the
// value, the base and each modifier, with `when` in each line. The AvApplier
// calls it right after it applied the actor's AvDeltas, on the same thread.
void testLogActorValues(std::string_view when, RE::Actor& actor);

// Logs what the skill XP hooks (SkillXp.h) did with one award, with the
// thread. For a use, `factor` is nullopt when there is no service or the
// player has no stats, and `added` is the XP the game gets.
void testLogSkillXpUse(const SkillXpAward& award, const std::optional<SkillUseFactor>& factor, float added);
void testLogSkillXpGrant(const SkillXpAward& award);

// When a menu closes, runs the commands of the file kTestCsfFile names
// through the interface of Custom Skills Framework (CSF), once for each
// change of the file: one per line, "advance <skill ID> <magnitude>" or
// "increment <skill ID> <count>". Two more change the stats service, as the
// API (A1) will: "modifier <stat> <amount>" sets a modifier on the player's
// stat, and "skillxp <skill key> <m>" an XP modifier on the skill's XP, each
// under the test's key; an amount of 0 undoes it. The skyrim-mcp bridge can neither call
// CSF's interface nor open the console, but it can close a menu. Call once,
// at kDataLoaded.
void testRegisterCsfCommands();
}
