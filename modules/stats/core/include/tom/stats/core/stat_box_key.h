#pragma once

// When a key or gamepad button opens the stat box (ST-24; Stats plan, U1).

#include <cstdint>

namespace tom::stats
{

// The INI's key and gamepad button, as SKSE key codes (Settings::statBoxKey
// and statBoxGamepadButton).
struct StatBoxKeys
{
	std::uint32_t key = 0;
	std::uint32_t gamepadButton = 0;
};

// What the game shows when a key goes down.
struct KeyContext
{
	bool skillsMenuOpen = false;
	bool typing = false;             // text is being entered, e.g. in the console
	bool messageBoxWaiting = false;  // a message box, of any mod, waits for its answer
};

// Whether the key with that SKSE key code, going down, opens the stat box:
// one of the two keys, in the skills menu alone.
[[nodiscard]] bool opensStatBox(std::uint32_t keyCode, const StatBoxKeys& keys, const KeyContext& context);

}
