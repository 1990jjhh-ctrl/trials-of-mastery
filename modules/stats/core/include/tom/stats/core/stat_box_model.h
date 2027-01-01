#pragma once

// The pages of the stat box and the flow between them (ST-21, ST-22, ST-24,
// Stats plan, C9). It has no UI: the game layer shows each Page as a message
// box and passes the index of the pressed button to press().

#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/effects.h"
#include "tom/stats/core/error.h"
#include "tom/stats/core/stat_box_sections.h"
#include "tom/stats/core/stat_registry.h"
#include "tom/stats/core/stats_service.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace tom::stats
{

// A line of text. When it is too wide for the menu, the name loses its end and
// the rest stays (ST-24): "Charisma" and " (CHA) 12 (40 / 100 XP)" on the
// overview, "Charisma" and ": 12" in a list. A group's name and a provider's
// line (ST-26) are all name (Stats plan, assumption 21).
struct TextLine
{
	std::string name;
	std::string rest;

	bool operator==(const TextLine&) const = default;
};

// A stat's row in a list of the stat menu (ST-21): its short name on the
// button and its full name and value next to it, e.g. "CHA" and
// "Charisma: 12". A stat without a display name has only the value there
// (Stats plan, assumption 21).
struct StatRow
{
	std::string button;
	TextLine    detail;

	bool operator==(const StatRow&) const = default;
};

struct Button
{
	std::string            text;                // in the message box, e.g. "Charisma (CHA) 12"
	std::optional<StatRow> row = std::nullopt;  // for a stat's button only

	bool operator==(const Button&) const = default;
};

// How the stat menu lays a page out; the message box has one layout for both.
enum class PageLayout
{
	Columns,  // the actions on the left, the text on the right (ST-24)
	List,     // one row per button (ST-21)
};

struct Page
{
	PageLayout layout = PageLayout::Columns;
	// E.g. "Page 2 / 3" or "Warrior (1 / 2)", or empty. It does not count
	// toward the lines per page (Stats plan, assumption 21).
	std::string           heading;
	std::vector<TextLine> lines;  // the sections, or "Free points: 3"
	std::vector<Button>   buttons;
	// The index of the button that Escape and the gamepad's B press (ST-24):
	// "Back" in a list, "Cancel" or "OK" on the overview. The message box
	// does not use it; there the game picks the button (Stats plan,
	// assumption 19).
	std::size_t cancelButton = 0;

	bool operator==(const Page&) const = default;
};

// The text of the message box that shows the page. The box has no place for a
// heading of its own, so it is the first line.
[[nodiscard]] std::string messageText(const Page& page);

// The box is closed; the next opening starts a new StatBoxModel.
struct Closed
{
	bool operator==(const Closed&) const = default;
};

// What a press did to the page shown, for the menu's highlight (ST-21) and its
// pause after a page change (ST-24; Stats plan, assumption 21).
enum class PageChange
{
	Opened,      // another overview or list, or a page that changed by itself
	Turned,      // another page of the same one
	PointSpent,  // the same page of the same list, with a point less
	Unchanged,   // the press did nothing, or it closed the box
};

struct PressResult
{
	std::variant<Page, Closed> next;
	PageChange                 change = PageChange::Unchanged;
	// The AvDeltas of the free point the press assigned, if it assigned one
	// (ST-10); the game layer applies them to the player.
	std::vector<AvDelta> deltas;
	// Why the press changed nothing, for the log: a button the page does not
	// have, a page that changed while it was shown, or a free point the
	// service did not assign.
	std::optional<Error> error;
};

// The size of the message boxes that show the pages.
struct StatBoxLayout
{
	// The most buttons one message box can show. The model raises it to 4,
	// the most an overview page needs: "Level Up", "Next", "Back", "Cancel".
	std::size_t maxButtons = 0;
	// The most lines of text one message box shows, the INI's LinesPerPage
	// (ST-24, Settings::statBoxLinesPerPage). A page's heading does not count
	// (Stats plan, assumption 21). The model raises it to 2, a group name and
	// one line.
	std::size_t linesPerPage = 0;
};

// The stat box of the player. It reads every value from the service when it
// builds a page, so a page always shows the current values.
//
// The first page lists the active stats in sections, one per group with an
// active stat, each under the group's name and separated by an empty line
// (ST-24; Stats plan, assumption 17). A stat's line holds its label, its
// effective value and its XP toward the next point, e.g.
// "Intelligence (INT) 12 (40 / 100 XP)". A section whose group is the
// namespace of a provider in StatBoxSections shows the provider's lines in
// place of the stat lines (ST-26); the Level Up pages still show its stats.
//
// When the sections need more lines than one box shows, the first page is
// the first of several (ST-24; Stats plan, assumption 17). Each page holds as
// many whole sections, in order, as fit; a section longer than a page gets
// pages of its own, as few as it needs, with its lines spread evenly, each
// headed "<group> (<i> / <k>)". Each of several pages has the heading
// "Page <i> / <k>" (Stats plan, assumption 21). Every page closes with "OK",
// or offers "Level Up" and "Cancel" while free points are pending and no module
// has claimed point assignment (ST-21, ST-22). A page with a following one has
// "Next", and from the second page on, "Back" leads to the previous one. The
// buttons come in the order "Level Up", "Next", "Back", then "Cancel" or "OK"
// (Stats plan, assumption 21). "Cancel" closes the box and leaves the points
// pending. "Level Up" shows the pending points and one button per stat that
// takes free points (ST-2) with its label and effective value, then "Back" to
// the page "Level Up" was pressed on; each stat button assigns one point, and
// the last point leads back to the first page. When those stats and "Back"
// need more buttons than one box has, "Level Up" shows one button per group
// instead, and each group shows its stats (ST-21). A list of buttons, the
// groups or one group's stats, that does not fit with "Back" either is split
// into pages with its buttons spread evenly, each page but the last with
// "Next" before "Back", under the heading "Level Up (<i> / <k>)" or
// "<group> (<i> / <k>)" (Stats plan, assumptions 17 and 21). On one page, a
// group's stats have the group's name as the heading and the other lists have
// none. "Back" on the first page leaves the list, from the second page on it
// leads to the previous one.
//
// Groups come in the order of ST-21: the groups the stats files name except
// Other, then the other groups in the order of their first active stat, so
// the namespace groups follow their registration, then Other. Within a group
// the stats keep the registry order.
class StatBoxModel
{
public:
	// The service and the tables must outlive the model. tables are the ones
	// the service was built from, for each stat's group, display name and
	// short name and for the order of the groups (ST-21, ST-24). A stat
	// without an entry is in its namespace's group, or in Other.
	//
	// Calls the provider of each section the first page shows, once, and
	// keeps its lines while the model lives, so a module's changes show at
	// the next opening (Stats plan, assumption 17). A provider that throws
	// leaves its section with the stat lines and adds to errors().
	StatBoxModel(StatsService& service, const Tables& tables, const StatBoxSections& sections, StatBoxLayout layout);

	// The page to show now.
	[[nodiscard]] Page page() const;

	// All pages of the overview or list that page() is one of, in order, so
	// that the stat menu can give them one size (Stats plan, assumption 21).
	[[nodiscard]] std::vector<Page> pages() const;

	// Presses the button with that index on the current page.
	[[nodiscard]] PressResult press(std::size_t button);

	// Presses the button of a message box that shows the page `shown`. When
	// the page has changed since, such as by a level-up that granted points
	// behind the open box, the button may mean something else now: then it
	// presses nothing, and the result holds the current page and the error.
	[[nodiscard]] PressResult press(std::size_t button, const Page& shown);

	// The section providers that failed in the constructor, for the log.
	[[nodiscard]] const std::vector<Error>& errors() const { return errors_; }

private:
	enum class Screen
	{
		Stats,    // the overview pages
		LevelUp,  // the stats to assign a free point to, or their groups
		Group,    // the stats of one group
	};

	struct Close
	{};
	struct Open
	{
		Screen      screen;
		std::string group;     // for Screen::Group
		std::size_t page = 0;  // the index of the screen's page to show
	};
	struct Assign
	{
		StatId stat;
	};
	using Action = std::variant<Close, Open, Assign>;

	// A page with the action of each of its buttons.
	struct View
	{
		Page                page;
		std::vector<Action> actions;

		void add(Button button, Action action)
		{
			page.buttons.push_back(std::move(button));
			actions.push_back(std::move(action));
		}
		void add(std::string_view text, Action action) { add(Button{ .text = std::string(text) }, std::move(action)); }
	};

	// The screen to show: the first page once no point is left to assign.
	[[nodiscard]] Screen screen() const;
	[[nodiscard]] bool   canAssign() const;

	// The page to show now.
	[[nodiscard]] View view() const;
	// All pages of the current screen, at least one.
	[[nodiscard]] std::vector<View> views() const;
	[[nodiscard]] std::vector<View> statsViews() const;
	[[nodiscard]] std::vector<View> levelUpViews() const;
	[[nodiscard]] std::vector<View> groupsViews(const std::vector<StatId>& stats) const;
	[[nodiscard]] std::vector<View> groupViews() const;
	// One button per stat, which assigns it a point.
	[[nodiscard]] View statItems(std::vector<StatId> stats) const;
	// The pages of the list of items on the current screen: each has its
	// items, then "Next" if a page follows, then "Back", which opens back from
	// the first page. The text names the free points; the heading is
	// "<title> (<i> / <k>)" when the list has pages, or else unpagedTitle.
	[[nodiscard]] std::vector<View> listViews(View items, const Open& back, std::string_view title, std::string_view unpagedTitle) const;

	// The active stats that take free points (ST-2).
	[[nodiscard]] std::vector<StatId> assignableStats() const;

	// The lines of each overview page: the sections of the active stats.
	[[nodiscard]] std::vector<std::vector<TextLine>> overviewLines() const;
	// The provider's lines of the group, or the lines of its stats among
	// stats.
	[[nodiscard]] std::vector<TextLine> sectionLines(const std::string& group, const std::vector<StatId>& stats) const;

	// The short name, or the name without the namespace (ST-24).
	[[nodiscard]] std::string shortName(const StatId& stat) const;
	// The display name, if the stats table has one.
	[[nodiscard]] std::optional<std::string> displayName(const StatId& stat) const;
	// "<display name> (<short name>)", or the short name alone (ST-24). The
	// bracket is the rest of the line.
	[[nodiscard]] TextLine label(const StatId& stat) const;
	// The label and the effective value, and the same as a row; without the
	// value when the player has none to read.
	[[nodiscard]] Button statButton(const StatId& stat) const;

	[[nodiscard]] std::string groupOf(const StatId& stat) const;
	// The groups of the stats, each once, in the order of ST-21.
	[[nodiscard]] std::vector<std::string> groupsOf(const std::vector<StatId>& stats) const;

	// The index of the screen's page, shown up to its last page.
	[[nodiscard]] std::size_t pageOf(Screen screen) const;
	// Shows the page the action opens.
	void show(const Open& open);
	// Shows the first overview page.
	void startOver();

	StatsService& service_;
	const Tables& tables_;
	StatBoxLayout layout_;
	Screen        screen_ = Screen::Stats;
	std::string   group_;  // the group of Screen::Group
	std::size_t   overviewPage_ = 0;
	std::size_t   levelUpPage_ = 0;
	std::size_t   groupPage_ = 0;
	// The lines of the sections that a provider filled, by group.
	std::map<std::string, std::vector<std::string>> providedLines_;
	std::vector<Error>                              errors_;
};

}
