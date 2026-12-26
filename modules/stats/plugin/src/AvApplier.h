#pragma once

#include "tom/stats/core/stats_service.h"

#include <string_view>

namespace tom::stats
{
class AddressLookup;

// Finds out whether the log can show the permanent modifiers that
// applyAvDeltas() changes; if not, that is logged and the AvDeltas are applied
// all the same. Call once, at kDataLoaded, before the stats service exists.
void prepareAvDeltaLog(const AddressLookup& ids);

// The AvApplier of G3 (ST-10, Stats plan): applies the AvDeltas of the service
// to the actors. Each one is added to the permanent modifier of its actor
// value, the one the console's modav and Papyrus' ModActorValue change. The
// base, which holds the race's values, the temporary modifier of Fortify
// effects and the damage stay as they are.
//
// Each AvDelta is the difference the service's stored contribution just took,
// and the save holds both the permanent modifiers and those contributions. So
// every AvDelta is applied exactly once, and nothing else is: neither the
// stored contributions at a load nor anything at a revert. While the session
// keeps the save's STAT record (Serialization.h), none is applied at all: its
// stats are not saved, the game's permanent modifiers are, and they must stay
// at the kept record's contributions.
//
// Threads: the AvDeltas are applied on the thread the game calls the plugin
// on, after withService() returned, never under its lock (Service.h). In the
// G3 check, a race switch arrived on a worker thread, the one on which the
// game had just switched the actor's race, and an SKSE task queued from there
// ran on that same worker thread, so deferring gained nothing. Each
// application logs its thread.
//
// What cannot be applied (an actor value the game does not know, an amount
// too large for a float, an actor not in this game) is logged and skipped,
// and the service keeps its contribution: log only, as D9 has it for hooks.
void applyAvDeltas(std::string_view cause, const AvDeltasByActor& deltas);
}
