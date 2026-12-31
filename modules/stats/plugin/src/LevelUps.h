#pragma once

#include <cstdint>

namespace tom::stats
{
class AddressLookup;

// The player's level-ups (ST-6, ST-18, ST-19, ST-20, ST-23; Stats plan, G5).
// A level-up counts only where the skills menu would open the vanilla LevelUp
// menu, which the hook of LevelUpHook.h replaces: the level and the perk point
// are the game's own, the +10 reward is never granted, and the service grants
// the free points of one level and advances at multiples of N. A level change
// that bypasses that flow (setlevel, AdvancePCLevel, UpdateLevel) reaches
// none of this, so it grants no free points and advances nothing (ST-18);
// LevelIncrease::Event is not used, since UpdateLevel sends it too.

// Installs the LevelUp menu hook when a stats service exists. Without one
// (the configuration could not be loaded), the game is left as it is
// (Service.h): the vanilla LevelUp menu and its reward stay for the session
// and level-ups grant no free points and advance nothing. A hook that cannot
// be installed has the same result and is only logged (D9, docs/stats/PRD.md
// section 8). Call once, at kDataLoaded, after the service is built.
void installLevelUpHandling(const AddressLookup& ids);

// One real level-up of the player to `level`, called by the LevelUp menu
// hook alone, after the game finished it. `anotherPending` says whether the
// XP still covers the next level, which the skills menu then runs at its next
// update. Grants the points through StatsService::onPlayerLevelUp() and,
// after the last of consecutive level-ups, opens the stat box (StatBox.h).
// Runs on the thread of the skills menu and logs it.
void handlePlayerLevelUp(std::int32_t level, bool anotherPending);
}
