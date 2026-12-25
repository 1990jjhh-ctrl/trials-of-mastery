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
}
