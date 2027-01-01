#pragma once

#include "tom/stats/core/stat_box_model.h"

#include <cstddef>
#include <expected>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
class AddressLookup;

// The menu's name in the game's UI.
inline constexpr std::string_view kStatMenuName = "TrialsOfMasteryStatMenu";

// A menu of the plugin's own that shows one Page after the other (ST-21, ST-24;
// Stats plan, U3), with the movie of modules/stats/menu. It knows pages and
// buttons only, no stats: whoever shows it decides what a press does.
//
// Threads: registerStatMenu() runs at kDataLoaded, showStatMenu() and
// statMenuOpen() on any thread, and the callbacks on the thread of the game's
// menus.

// Registers the menu with the game. Fails with the reason for the log, such as
// an ID that the Address Library does not have; showStatMenu() then refuses
// every view. Call once, at kDataLoaded.
[[nodiscard]] std::expected<void, std::string> registerStatMenu(const AddressLookup& ids);

struct MenuView
{
	Page              page;
	std::vector<Page> all;  // all pages of its overview or list, for the panel's size
	PageChange        change = PageChange::Opened;
};

// Exactly one of them is called, once, for each view that showStatMenu() takes,
// with one exception: none, if the game loses the request to open the menu, as
// it does while its queue for the UI is full (13631). The menu then counts as
// open for the rest of the session. An exception is logged. Do not hold a lock that they take while calling
// showStatMenu().
struct MenuCallbacks
{
	// The button with that index was pressed, or Escape or the gamepad's B for
	// Page::cancelButton. It may show the next view, which takes the place of
	// this one in the open menu; if it shows none, the menu closes.
	std::function<void(std::size_t button)> pressed;
	// The menu cannot be used; the log has the reason. It is gone by then, so
	// this may show something else.
	std::function<void()> failed;
	// The menu went away without a press.
	std::function<void()> closed;
};

// Shows the view: in the open menu when `pressed` calls it, and otherwise by
// asking the game to open the menu, which it does later. So a movie that cannot
// be used is reported by `failed`. Returns false, logged, if it refuses the
// view, and then calls none of the callbacks: while the menu is open, for a
// call from anywhere but `pressed` and for a second one from there; for a page
// that does not have its cancelButton; and for an empty view.all.
//
// Opened and Turned fit the panel to view.all and put the highlight on the
// first button, as does the first view, whatever its change; PointSpent and
// Unchanged leave both as they are. A press right after a page appeared is
// ignored, and logged (ST-24).
[[nodiscard]] bool showStatMenu(MenuView view, MenuCallbacks callbacks);

// Whether the menu is open: from the showStatMenu() that asks for it until just
// before `closed` or `failed` is called, or until it has closed after a press
// that showed no next view.
[[nodiscard]] bool statMenuOpen();
}
