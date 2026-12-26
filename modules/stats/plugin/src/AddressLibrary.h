#pragma once

#include <expected>
#include <string>

namespace tom::stats
{
// Whether CommonLibSSE-NG can load the Address Library file of the running
// game version. Fails with the reason for the log. The library loads the file
// at the first ID it looks up, and shows a message box and ends the game if it
// cannot; it looks none up before this plugin asks for one. So call this
// first, at plugin load, and look up no ID if it fails.
//
// SKSE checks at startup that it can open the file. If not, it does not load
// this plugin and shows its own message, so a missing file never gets here.
[[nodiscard]] std::expected<void, std::string> checkGameAddressLibrary();

// Whether the Address Library has the IDs that find the player, the other
// actors, and an actor value by its name. Fails with the reason for the log.
// Without one of them, the module is off as with a file it cannot use
// (docs/stats/PRD.md#8-constraints), so the rest of the plugin looks them up
// unchecked. Call it only once checkGameAddressLibrary() passed.
//
// Actor values count because of the save: with AvDeltas only skipped, it would
// hold contributions the game never got, and no later load would apply them.
[[nodiscard]] std::expected<void, std::string> checkCharacterLookup();
}
