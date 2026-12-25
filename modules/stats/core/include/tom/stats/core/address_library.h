#pragma once

// Checking an Address Library file before CommonLibSSE-NG loads it (Stats
// plan, G6a). The library shows a message box and ends the game for a file it
// cannot use, at the first address the plugin asks for.

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <string>

namespace tom::stats
{

// A game version as major, minor, patch and build.
using GameVersion = std::array<std::uint16_t, 4>;

// Whether CommonLibSSE-NG can load a versionlib file with these bytes for the
// game version: a format it reads (1, 2 or 5), the game's version, and every
// entry the header counts. Fails with the reason for the log.
[[nodiscard]] std::expected<void, std::string> checkAddressLibrary(std::span<const std::uint8_t> file,
	const GameVersion&                                                                           game);

}
