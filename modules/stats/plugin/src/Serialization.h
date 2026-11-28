#pragma once

#include "tom/stats/core/stats_service.h"

namespace tom::stats
{
// Stores the stats service's save state in the SKSE co-save and puts it back
// at a load (docs/stats/PLAN.md, G2, C8); a revert, at a new game or before a
// load, forgets it. Call once, in SKSEPluginLoad.
void registerSerialization();

// Takes the AvDeltas of the load's restore (C8's restore()): the changes
// since the save, e.g. from a patched effect curve. They are applied at
// kPostLoadGame, once the game has restored the actors' permanent modifiers.
[[nodiscard]] AvDeltasByActor takeRestoreDeltas();
}
