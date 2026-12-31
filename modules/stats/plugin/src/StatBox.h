#pragma once

#include "tom/stats/core/config/settings.h"
#include "tom/stats/core/config/tables.h"

#include <string_view>

namespace tom::stats
{
class AddressLookup;

// The stat box (ST-21, ST-22, ST-24; Stats plan, U1): shows the pages of
// StatBoxModel as message boxes, one after the other, and applies what the
// player presses.
//
// Threads: the key, the level-ups and the answers arrive on the thread of the
// game's menus. The model works on the stats service, so it is built and used
// only inside withService() (Service.h); the box is shown and the AvDeltas are
// applied after that.

// Keeps the settings and the tables for the box; the tables must be those of
// the stats service. Call once, at kDataLoaded, after the service is installed.
void configureStatBox(const Settings& settings, Tables tables);

// Registers what opens the box by key: a sink for the skills menu and one for
// the input. Without a stats service, or if one cannot be registered, the stat
// box is off for the session, for level-ups too, which is only logged: free
// points stay pending. Call once, at kDataLoaded, after the configuration is
// loaded.
void installStatBox(const AddressLookup& ids);

// Opens the box on its first page; `cause` is for the log. While the stat box
// is open already, it stays, and the next button shows what changed
// (StatBoxModel::press()). Never throws; what fails is logged.
void openStatBox(std::string_view cause);
}
