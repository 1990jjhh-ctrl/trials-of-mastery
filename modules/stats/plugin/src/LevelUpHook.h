#pragma once

namespace tom::stats
{
class AddressLookup;

// Replaces the vanilla level-up menu (docs/stats/PLAN.md, spike S1): where the
// skills menu would open the LevelUp menu, the level-up is finished at once,
// without the +10 Health/Magicka/Stamina reward, and the "Leveling Up"
// tutorial that asks for that choice is not shown. Each level-up finished so
// goes to handlePlayerLevelUp() (LevelUps.h). Call once, at kDataLoaded,
// through installLevelUpHandling(). Returns false, logged, if it cannot be
// installed: an ID or a patch site is not found, the trampoline has no room or
// a call cannot be written. The game's level-up then stays as it is, also when
// one of the two calls is already written (HookSites.h).
[[nodiscard]] bool installLevelUpHook(const AddressLookup& ids);

// Logs the player's level, perk points, XP and Health/Magicka/Stamina, and the
// thread, when the skills menu or the LevelUp menu opens or closes, and on
// every LevelIncrease event, which counts no level-up (ST-18). Evidence of
// spike S1 and the G5 check; call once, at kDataLoaded. What cannot be
// registered is only logged; the level-ups do not need it.
void registerLevelUpDiagnostics(const AddressLookup& ids);
}
