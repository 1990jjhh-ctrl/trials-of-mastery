#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
class AddressLookup;

// The game's own message box (ST-24, ST-28; Stats plan, U1 and K1), with its
// buttons one below the other. Every other field keeps the default of the
// game's factory, so what Escape and the gamepad's B do is the game's
// (docs/stats/PLAN.md, assumption 19).

// Whether the Address Library has what the functions below look up. Fails with
// the reason for the log; then call none of them.
[[nodiscard]] std::expected<void, std::string> checkMessageBoxes(const AddressLookup& ids);

struct MessageBox
{
	std::string_view         name;  // for the log; a literal
	std::string              text;
	std::vector<std::string> buttons;
};

// Gets the index of the pressed button. Runs on the thread on which the game
// answers the box, after the box has left the game's queue, so it may show the
// next one, which then takes the place of the first. An exception is logged.
// It is destroyed without a call when the box goes away unanswered.
using MessageBoxAnswer = std::function<void(std::size_t button)>;

// Queues the box, which the game shows on top of the open menus. Returns
// false, logged, if the game gave no box to fill. Do not call it while holding
// a lock that the answer takes.
[[nodiscard]] bool showMessageBox(const MessageBox& box, MessageBoxAnswer answer);

// Whether a message box, of this plugin or not, waits for its answer.
[[nodiscard]] bool messageBoxWaiting();
}
