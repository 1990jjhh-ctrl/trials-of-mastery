#pragma once

namespace tom::stats
{
class AddressLookup;

// Loads the INI and the four tables (docs/stats/PLAN.md, G1), logs what the
// load found and installs the StatsService (Service.h) built from them. Call
// once, at kDataLoaded. Without the game's data handler or tables that can be
// built there is no service; the log then says why.
void loadConfigurationAndService(const AddressLookup& ids);
}
