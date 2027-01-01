// The stat box pages and the flow between them (ST-2, ST-21, ST-22, ST-24).
#include "tom/stats/core/stat_box_model.h"

#include "stats_service_fixture.h"

#include "tom/stats/core/config/settings.h"
#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/effects.h"
#include "tom/stats/core/stat_box_sections.h"
#include "tom/stats/core/stat_registry.h"
#include "tom/stats/core/stat_value.h"
#include "tom/stats/core/stats_service.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using tom::stats::AvDelta;
using tom::stats::Button;
using tom::stats::Closed;
using tom::stats::FreePoints;
using tom::stats::messageText;
using tom::stats::Page;
using tom::stats::PageChange;
using tom::stats::PageLayout;
using tom::stats::PressResult;
using tom::stats::SectionProvider;
using tom::stats::StatBoxLayout;
using tom::stats::StatBoxModel;
using tom::stats::StatBoxSections;
using tom::stats::StatRow;
using tom::stats::StatsService;
using tom::stats::StatValue;
using tom::stats::Tables;
using tom::stats::TextLine;

using namespace service_test;

namespace
{
// The message box's text on the first page of a player whose stats are all at
// their default base of 10 (Stats plan, C9b), 15 lines.
const std::string kDefaultStatsText =
	"Warrior\n"
	"Strength (STR) 10 (0 / 100 XP)\n"
	"Constitution (CON) 10 (0 / 100 XP)\n"
	"Endurance (END) 10 (0 / 100 XP)\n"
	"\n"
	"Mage\n"
	"Intelligence (INT) 10 (0 / 100 XP)\n"
	"Wisdom (WIS) 10 (0 / 100 XP)\n"
	"\n"
	"Thief\n"
	"Dexterity (DEX) 10 (0 / 100 XP)\n"
	"Perception (PER) 10 (0 / 100 XP)\n"
	"\n"
	"Other\n"
	"Charisma (CHA) 10 (0 / 100 XP)";

using Lines = std::vector<TextLine>;

// The same player's sections, as the lines of a page.
const Lines kWarriorSection{ { "Warrior", "" }, { "Strength", " (STR) 10 (0 / 100 XP)" },
	{ "Constitution", " (CON) 10 (0 / 100 XP)" }, { "Endurance", " (END) 10 (0 / 100 XP)" } };
const Lines kMageSection{ { "Mage", "" }, { "Intelligence", " (INT) 10 (0 / 100 XP)" },
	{ "Wisdom", " (WIS) 10 (0 / 100 XP)" } };
const Lines kThiefSection{ { "Thief", "" }, { "Dexterity", " (DEX) 10 (0 / 100 XP)" },
	{ "Perception", " (PER) 10 (0 / 100 XP)" } };
const Lines kOtherSection{ { "Other", "" }, { "Charisma", " (CHA) 10 (0 / 100 XP)" } };

// The sections on one page, with an empty line between them.
Lines onePage(const std::vector<Lines>& sections)
{
	Lines result;
	for (const Lines& section : sections) {
		if (!result.empty()) {
			result.emplace_back();
		}
		result.insert(result.end(), section.begin(), section.end());
	}
	return result;
}

const Lines kDefaultStatsLines = onePage({ kWarriorSection, kMageSection, kThiefSection, kOtherSection });

// The default first page with a section before Other.
std::string withSection(const std::string& section)
{
	std::string text = kDefaultStatsText;
	return text.insert(text.find("\n\nOther\n"), "\n\n" + section);
}

// The button of a stat with a display name (ST-21, ST-24).
Button statButton(std::string_view displayName, std::string_view shortName, int value)
{
	return Button{ .text = std::format("{} ({}) {}", displayName, shortName, value),
		.row = StatRow{ .button = std::string(shortName), .detail = { std::string(displayName), std::format(": {}", value) } } };
}

// The button of a stat without a display name (Stats plan, assumption 21).
Button statButton(std::string_view shortName, int value)
{
	return Button{ .text = std::format("{} {}", shortName, value),
		.row = StatRow{ .button = std::string(shortName), .detail = { "", std::to_string(value) } } };
}

// The core stats' buttons in registry order.
const std::vector<Button> kCoreStatButtons{ statButton("Strength", "STR", 10), statButton("Dexterity", "DEX", 10),
	statButton("Constitution", "CON", 10), statButton("Intelligence", "INT", 10), statButton("Wisdom", "WIS", 10),
	statButton("Perception", "PER", 10),
	statButton("Endurance", "END", 10), statButton("Charisma", "CHA", 10) };

// The buttons, then "Back" (Stats plan, assumption 21).
std::vector<Button> withBack(std::vector<Button> buttons)
{
	buttons.push_back(Button{ "Back" });
	return buttons;
}

// A page of the overview, where Escape presses its last button, "Cancel" or
// "OK" (ST-24).
Page overview(std::string heading, Lines lines, std::vector<Button> buttons)
{
	const std::size_t last = buttons.size() - 1;
	return Page{ .layout = PageLayout::Columns,
		.heading = std::move(heading),
		.lines = std::move(lines),
		.buttons = std::move(buttons),
		.cancelButton = last };
}

// A page of a list, the stats, the groups or one group's stats, where Escape
// presses its last button, "Back" (ST-24).
Page list(std::string heading, int freePoints, std::vector<Button> buttons)
{
	const std::size_t last = buttons.size() - 1;
	return Page{ .layout = PageLayout::List,
		.heading = std::move(heading),
		.lines = { { "Free points", std::format(": {}", freePoints) } },
		.buttons = std::move(buttons),
		.cancelButton = last };
}

// Room for every stat button and "Back", so the box needs no group pages.
constexpr std::size_t kRoomForAll = 12;
// Room for every line, so the first page is the only overview page.
constexpr std::size_t kRoomForAllLines = 100;

struct CoreName
{
	std::string_view name;
	std::string_view displayName;
	std::string_view group;
};

constexpr std::array<CoreName, 8> kCoreNames{ { { "STR", "Strength", "Warrior" },
	{ "CON", "Constitution", "Warrior" }, { "END", "Endurance", "Warrior" }, { "INT", "Intelligence", "Mage" },
	{ "WIS", "Wisdom", "Mage" }, { "DEX", "Dexterity", "Thief" }, { "PER", "Perception", "Thief" },
	{ "CHA", "Charisma", "Other" } } };

// The fixture's tables with the display names, short names, groups and group
// order of the shipped default (C3a). Mod:Luck names no group, so it is in
// its namespace's group, as buildTables() puts it.
Tables defaultTables()
{
	Tables result = tables();
	for (const auto& core : kCoreNames) {
		auto& entry = result.stats[StatId{ std::string(core.name) }];
		entry.displayName = std::string(core.displayName);
		entry.shortName = std::string(core.name);
		entry.group = std::string(core.group);
	}
	result.stats[kLuck].group = "Mod";
	result.statGroups = { "Warrior", "Mage", "Thief", "Other" };
	return result;
}

// Adds the entry of a registered stat at a default base of 7.
void addEntry(Tables& tables, const StatId& stat, std::string group, std::optional<std::string> displayName = {},
	std::optional<std::string> shortName = {})
{
	auto& entry = tables.stats[stat];
	entry.group = std::move(group);
	entry.displayName = std::move(displayName);
	entry.shortName = std::move(shortName);
	entry.defaultBase = 7;
}

// The player of a service over the tables, and boxes over both and the
// section providers.
struct Fixture
{
	Tables          boxTables;
	StatsService    stats;
	StatBoxSections sections;

	explicit Fixture(Tables tables = defaultTables()) :
		boxTables(std::move(tables)),
		stats(tom::stats::Settings{}, boxTables, kPlayer)
	{
		REQUIRE(stats.addActor(kPlayer, "ImperialRace"));
	}

	[[nodiscard]] StatBoxModel box(std::size_t maxButtons = kRoomForAll, std::size_t linesPerPage = kRoomForAllLines)
	{
		return StatBoxModel(stats, boxTables, sections,
			StatBoxLayout{ .maxButtons = maxButtons, .linesPerPage = linesPerPage });
	}

	// The line of the stat with that label on the first page.
	[[nodiscard]] std::string lineOf(std::string_view label)
	{
		const std::string text = messageText(box().page());
		const auto        start = text.find(std::string(label) + ' ');
		REQUIRE(start != std::string::npos);
		return text.substr(start, text.find('\n', start) - start);
	}
};

// The page the press leads to; fails the test if the press closed the box.
Page nextPage(const PressResult& result)
{
	REQUIRE(std::holds_alternative<Page>(result.next));
	return std::get<Page>(result.next);
}

bool closes(const PressResult& result)
{
	return std::holds_alternative<Closed>(result.next) && !result.error;
}

// The overview pages from the current one on, followed with "Next".
std::vector<Page> overviewPages(StatBoxModel& box)
{
	std::vector<Page> pages{ box.page() };
	while (true) {
		const auto& buttons = pages.back().buttons;
		const auto  next = std::ranges::find(buttons, Button{ "Next" });
		if (next == buttons.end()) {
			return pages;
		}
		pages.push_back(nextPage(box.press(static_cast<std::size_t>(next - buttons.begin()))));
	}
}
}

TEST_CASE("without pending points the box lists the stats in sections and closes with OK", "[stat_box]")
{
	Fixture      fixture;
	StatBoxModel box = fixture.box();

	CHECK(box.page() == overview("", kDefaultStatsLines, { { "OK" } }));
	CHECK(closes(box.press(0)));
}

TEST_CASE("the effective value shows rounded down", "[stat_box]")
{
	Fixture fixture;
	REQUIRE(fixture.stats.addXp(kPlayer, kStr, 140.0));
	REQUIRE(fixture.stats.setMultiplier(kPlayer, 1.5));

	// (10 + 1) * 1.5 = 16.5
	CHECK(messageText(fixture.box().page()).starts_with(
		"Warrior\n"
		"Strength (STR) 16 (40 / 200 XP)\n"
		"Constitution (CON) 15 (0 / 100 XP)\n"));
}

TEST_CASE("XP rounds down and the cost rounds up without floating-point noise", "[stat_box]")
{
	Fixture fixture;

	SECTION("XP just below the cost shows below it")
	{
		REQUIRE(fixture.stats.addXp(kPlayer, kStr, 99.99));
		CHECK(fixture.lineOf("Strength") == "Strength (STR) 10 (99 / 100 XP)");
	}

	SECTION("a cost above a whole number only by rounding shows as that number")
	{
		REQUIRE(fixture.stats.setR(1.1));
		REQUIRE(fixture.stats.addXp(kPlayer, kStr, 100.0));
		REQUIRE(tom::stats::cost(1.1, 1) > 110.0);
		CHECK(fixture.lineOf("Strength") == "Strength (STR) 11 (0 / 110 XP)");
	}

	SECTION("an infinite cost shows as --")
	{
		REQUIRE(fixture.stats.setValues(kPlayer, kStr, StatValue{ .base = 10, .accumulated = 0, .active = 2000, .xp = 0.0 }));
		CHECK(fixture.lineOf("Strength") == "Strength (STR) 2010 (0 / -- XP)");
	}

	SECTION("large numbers take a suffix")
	{
		REQUIRE(fixture.stats.setValues(kPlayer, kStr, StatValue{ .base = 10, .accumulated = 0, .active = 10, .xp = 12345.0 }));
		// The cost is 102 400.
		CHECK(fixture.lineOf("Strength") == "Strength (STR) 20 (12.3K / 103K XP)");
	}
}

TEST_CASE("labels of registered stats", "[stat_box][labels]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();

	SECTION("without display name and short name the label is the name without the namespace")
	{
		addEntry(tables, kLuc, "Luck");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc, FreePoints::OptedOut));

		CHECK(messageText(fixture.box().page()) == withSection("Luck\nLUC 7 (0 / 100 XP)"));
	}

	SECTION("with a display name only the short name is the name without the namespace")
	{
		addEntry(tables, kLuc, "Luck", "Luck");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc, FreePoints::OptedOut));

		CHECK(messageText(fixture.box().page()) == withSection("Luck\nLuck (LUC) 7 (0 / 100 XP)"));
	}

	SECTION("with a short name only the label is the short name")
	{
		addEntry(tables, kLuc, "Luck", std::nullopt, "Lk");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc, FreePoints::OptedOut));

		CHECK(messageText(fixture.box().page()) == withSection("Luck\nLk 7 (0 / 100 XP)"));
	}

	SECTION("a stat without a stats-table entry shows by its name without the namespace in its namespace's group")
	{
		addEntry(tables, kLuc, "Elsewhere", "Luck", "LUC");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc, FreePoints::OptedOut));
		// Only a test can build this: the box gets tables without the entry
		// the service registered the stat with (Stats plan, assumption 14).
		Tables withoutEntry = fixture.boxTables;
		withoutEntry.stats.erase(kLuc);

		const StatBoxModel box(fixture.stats, withoutEntry, fixture.sections, StatBoxLayout{ .maxButtons = kRoomForAll, .linesPerPage = kRoomForAllLines });

		CHECK(messageText(box.page()) == withSection("Luck\nLUC 7 (0 / 100 XP)"));
	}
}

TEST_CASE("the name of a line is what it loses when it is too wide", "[stat_box][lines]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();
	// The lines of the page with that index.
	const auto linesOf = [&tables, &kLuc](std::size_t linesPerPage, std::size_t page, const SectionProvider& provider) {
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc));
		if (provider) {
			REQUIRE(fixture.sections.set("Luck", provider));
		}
		StatBoxModel box = fixture.box(kRoomForAll, linesPerPage);
		return overviewPages(box).at(page).lines;
	};

	SECTION("a stat with a display name keeps its short name, value and XP")
	{
		addEntry(tables, kLuc, "Luck", "Fortune", "FOR");
		CHECK(linesOf(4, 3, {}) == Lines{ { "Luck", "" }, { "Fortune", " (FOR) 7 (0 / 100 XP)" } });
	}

	SECTION("a stat without a display name keeps its value and XP")
	{
		addEntry(tables, kLuc, "Luck");
		CHECK(linesOf(4, 3, {}) == Lines{ { "Luck", "" }, { "LUC", " 7 (0 / 100 XP)" } });
	}

	SECTION("a bracket or a colon in the display name belongs to the name")
	{
		addEntry(tables, kLuc, "Luck", "Luck (old): 3 (x)", "LUC");
		CHECK(linesOf(4, 3, {}) == Lines{ { "Luck", "" }, { "Luck (old): 3 (x)", " (LUC) 7 (0 / 100 XP)" } });
	}

	SECTION("a provider's line is all name, also with a value, and so is a group's name with its part")
	{
		addEntry(tables, kLuc, "Luck");
		const auto provider = [] { return std::vector<std::string>{ "Lockpicking +1 %", "Luck (LUC): 7", "Pickpocket" }; };
		CHECK(linesOf(3, 4, provider) == Lines{ { "Luck (1 / 2)", "" }, { "Lockpicking +1 %", "" }, { "Luck (LUC): 7", "" } });
	}
}

TEST_CASE("groups come in the stats files' order, then by registration, with Other last", "[stat_box][groups]")
{
	Tables tables = defaultTables();

	SECTION("namespace groups follow the stats files' groups in registration order")
	{
		addEntry(tables, StatId{ "B:Y" }, "B");
		addEntry(tables, StatId{ "A:X" }, "A");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(StatId{ "B:Y" }));
		REQUIRE(fixture.stats.registerStat(StatId{ "A:X" }));

		CHECK(messageText(fixture.box().page()) ==
			  "Warrior\n"
			  "Strength (STR) 10 (0 / 100 XP)\n"
			  "Constitution (CON) 10 (0 / 100 XP)\n"
			  "Endurance (END) 10 (0 / 100 XP)\n"
			  "\n"
			  "Mage\n"
			  "Intelligence (INT) 10 (0 / 100 XP)\n"
			  "Wisdom (WIS) 10 (0 / 100 XP)\n"
			  "\n"
			  "Thief\n"
			  "Dexterity (DEX) 10 (0 / 100 XP)\n"
			  "Perception (PER) 10 (0 / 100 XP)\n"
			  "\n"
			  "B\n"
			  "Y 7 (0 / 100 XP)\n"
			  "\n"
			  "A\n"
			  "X 7 (0 / 100 XP)\n"
			  "\n"
			  "Other\n"
			  "Charisma (CHA) 10 (0 / 100 XP)");
	}

	SECTION("a registered stat that names a stats-file group is in its section")
	{
		addEntry(tables, StatId{ "Mod:Arcana" }, "Mage", "Arcana", "ARC");
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(StatId{ "Mod:Arcana" }));

		CHECK(messageText(fixture.box().page()).contains(
			"Mage\n"
			"Intelligence (INT) 10 (0 / 100 XP)\n"
			"Wisdom (WIS) 10 (0 / 100 XP)\n"
			"Arcana (ARC) 7 (0 / 100 XP)\n"
			"\n"
			"Thief\n"));
	}

	SECTION("Other is last even when the stats files name it first")
	{
		tables.statGroups = { "Other", "Thief", "Mage", "Warrior" };
		Fixture fixture(tables);

		CHECK(messageText(fixture.box().page()) ==
			  "Thief\n"
			  "Dexterity (DEX) 10 (0 / 100 XP)\n"
			  "Perception (PER) 10 (0 / 100 XP)\n"
			  "\n"
			  "Mage\n"
			  "Intelligence (INT) 10 (0 / 100 XP)\n"
			  "Wisdom (WIS) 10 (0 / 100 XP)\n"
			  "\n"
			  "Warrior\n"
			  "Strength (STR) 10 (0 / 100 XP)\n"
			  "Constitution (CON) 10 (0 / 100 XP)\n"
			  "Endurance (END) 10 (0 / 100 XP)\n"
			  "\n"
			  "Other\n"
			  "Charisma (CHA) 10 (0 / 100 XP)");
	}

	SECTION("a group without an active stat has no section")
	{
		for (const auto* name : { "DEX", "PER" }) {
			tables.stats[StatId{ name }].group = "Warrior";
		}
		Fixture fixture(tables);

		CHECK_FALSE(messageText(fixture.box().page()).contains("Thief"));
	}
}

TEST_CASE("a section provider fills the section of its namespace's group", "[stat_box][sections]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();
	addEntry(tables, kLuc, "Luck", "Luck", "LUC");
	Fixture fixture(tables);
	REQUIRE(fixture.stats.registerStat(kLuc));
	fixture.stats.onPlayerLevelUp(2);
	const std::string statLines = withSection("Luck\nLuck (LUC) 7 (0 / 100 XP)");

	int  calls = 0;
	auto provider = [&calls] {
		++calls;
		return std::vector<std::string>{ "Lockpicking +1 %", "Pickpocket +2 %" };
	};
	REQUIRE(fixture.sections.set("Luck", provider));

	SECTION("its lines replace the stat lines, under the group name")
	{
		StatBoxModel box = fixture.box();

		CHECK(messageText(box.page()) == withSection("Luck\nLockpicking +1 %\nPickpocket +2 %"));
		CHECK(box.errors().empty());
	}

	SECTION("it is called once per model, also across presses")
	{
		StatBoxModel box = fixture.box();
		REQUIRE(calls == 1);

		REQUIRE(nextPage(box.press(0)).buttons.at(9) == Button{ "Back" });
		CHECK(messageText(nextPage(box.press(9))) == withSection("Luck\nLockpicking +1 %\nPickpocket +2 %"));
		CHECK(messageText(box.page()) == withSection("Luck\nLockpicking +1 %\nPickpocket +2 %"));
		CHECK(calls == 1);

		StatBoxModel next = fixture.box();
		CHECK(calls == 2);
	}

	SECTION("the Level Up page still shows the group's stats")
	{
		StatBoxModel box = fixture.box();

		CHECK(nextPage(box.press(0)).buttons[8] == statButton("Luck", "LUC", 7));
	}

	SECTION("a provider that removes itself does no harm")
	{
		auto removesItself = [&sections = fixture.sections] {
			sections.remove("Luck");
			return std::vector<std::string>{ "Lockpicking +1 %" };
		};
		REQUIRE(fixture.sections.set("Luck", removesItself));

		StatBoxModel box = fixture.box();

		CHECK(messageText(box.page()) == withSection("Luck\nLockpicking +1 %"));
		CHECK(fixture.sections.find("Luck") == nullptr);
	}

	SECTION("a provider that throws leaves the stat lines and an error")
	{
		auto throws = []() -> std::vector<std::string> { throw std::runtime_error("no luck"); };
		REQUIRE(fixture.sections.set("Luck", throws));

		StatBoxModel box = fixture.box();

		CHECK(messageText(box.page()) == statLines);
		REQUIRE(box.errors().size() == 1);
		CHECK(box.errors().front().message.contains("Luck"));
		CHECK(box.errors().front().message.contains("no luck"));
	}

	SECTION("after remove the stat lines are back")
	{
		fixture.sections.remove("Luck");

		CHECK(messageText(fixture.box().page()) == statLines);
	}
}

TEST_CASE("a provider whose namespace has no active stat adds no section", "[stat_box][sections]")
{
	Fixture fixture;
	int     calls = 0;
	auto    provider = [&calls] {
		++calls;
		return std::vector<std::string>{ "Lockpicking +1 %" };
	};
	REQUIRE(fixture.sections.set("Luck", provider));

	CHECK(messageText(fixture.box().page()) == kDefaultStatsText);
	CHECK(calls == 0);
}

TEST_CASE("pending points offer Level Up and Cancel, and Cancel keeps them", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box();

	CHECK(box.page() == overview("", kDefaultStatsLines, { { "Level Up" }, { "Cancel" } }));
	CHECK(closes(box.press(1)));
	CHECK(fixture.stats.pendingPoints() == 3);
}

TEST_CASE("Level Up assigns one point per press until none is pending", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box();

	CHECK(nextPage(box.press(0)) == list("", 3, withBack(kCoreStatButtons)));

	const PressResult first = box.press(2);  // CON
	CHECK_FALSE(first.error);
	CHECK(first.deltas == std::vector<AvDelta>{ { .actorValue = "Health", .delta = above(kHealthCurve, 1.0) } });
	auto buttons = kCoreStatButtons;
	buttons[2] = statButton("Constitution", "CON", 11);
	CHECK(nextPage(first) == list("", 2, withBack(buttons)));

	REQUIRE_FALSE(box.press(0).error);  // STR
	buttons[0] = statButton("Strength", "STR", 11);
	CHECK(box.page() == list("", 1, withBack(buttons)));

	// The last point leads back to the first page, which now closes with OK.
	const Page last = nextPage(box.press(0));
	CHECK(last.buttons == std::vector<Button>{ { "OK" } });
	CHECK(messageText(last).starts_with("Warrior\nStrength (STR) 12 (0 / 100 XP)\nConstitution (CON) 11 (0 / 100 XP)\n"));
	CHECK(fixture.stats.pendingPoints() == 0);
	CHECK(fixture.stats.read(kPlayer, kStr)->accumulated == 2);

	// Points granted while the box is still open start on the first page.
	fixture.stats.onPlayerLevelUp(3);
	CHECK(box.page().buttons == std::vector<Button>{ { "Level Up" }, { "Cancel" } });
}

TEST_CASE("Back leaves the Level Up page with the points still pending", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box();
	REQUIRE(std::holds_alternative<Page>(box.press(0).next));

	CHECK(nextPage(box.press(8)) == overview("", kDefaultStatsLines, { { "Level Up" }, { "Cancel" } }));
	CHECK(fixture.stats.pendingPoints() == 3);
}

TEST_CASE("a point-assignment claim leaves only OK", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	REQUIRE(fixture.stats.claimPointAssignment("Mod:Professions"));
	StatBoxModel box = fixture.box();

	CHECK(box.page() == overview("", kDefaultStatsLines, { { "OK" } }));
	CHECK(closes(box.press(0)));
	CHECK(fixture.stats.pendingPoints() == 3);
}

TEST_CASE("a registered stat shows like a core stat unless it is opted out of free points", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	const std::string text = withSection("Mod\nLuck 5 (0 / 100 XP)");

	SECTION("a stat that takes free points is on both pages")
	{
		REQUIRE(fixture.stats.registerStat(kLuck));
		StatBoxModel box = fixture.box();

		CHECK(messageText(box.page()) == text);
		auto buttons = kCoreStatButtons;
		buttons.push_back(statButton("Luck", 5));
		CHECK(nextPage(box.press(0)) == list("", 3, withBack(buttons)));
	}

	SECTION("an opted-out stat is on the first page only")
	{
		REQUIRE(fixture.stats.registerStat(kLuck, FreePoints::OptedOut));
		StatBoxModel box = fixture.box();

		CHECK(messageText(box.page()) == text);
		CHECK(nextPage(box.press(0)) == list("", 3, withBack(kCoreStatButtons)));
	}
}

TEST_CASE("a button the page does not have changes nothing", "[stat_box]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box();
	const Page   before = box.page();

	const PressResult result = box.press(2);

	CHECK(result.error);
	CHECK(nextPage(result) == before);
	CHECK(fixture.stats.pendingPoints() == 3);
}

namespace
{
const StatId kMight{ "Mod:Might" };    // a registered stat in the Warrior group
const StatId kFate{ "Fortune:Fate" };  // a registered stat in its namespace's group
const StatId kY{ "B:Y" };              // registered before A:X
const StatId kX{ "A:X" };

// The default tables with Mod:Might in Warrior and the others in their
// namespaces' groups.
Tables groupedTables()
{
	Tables result = defaultTables();
	addEntry(result, kMight, "Warrior", "Might", "MGT");
	addEntry(result, kFate, "Fortune", "Fate", "FAT");
	addEntry(result, kY, "B");
	addEntry(result, kX, "A");
	return result;
}

// The player with pending points; groupedBox() has room for 8 buttons, so
// the 8 core stats and "Back" need group pages.
struct GroupedBox : Fixture
{
	GroupedBox() :
		Fixture(groupedTables())
	{
		stats.onPlayerLevelUp(2);
	}

	[[nodiscard]] StatBoxModel groupedBox() { return box(8); }
};

const Page kGroupsPage = list("", 3, { { "Warrior" }, { "Mage" }, { "Thief" }, { "Other" }, { "Back" } });
}

TEST_CASE("stats and Back that fit in one box need no group pages", "[stat_box][groups]")
{
	GroupedBox   fixture;
	StatBoxModel box = fixture.box(9);

	CHECK(nextPage(box.press(0)) == list("", 3, withBack(kCoreStatButtons)));
}

TEST_CASE("stats and Back that do not fit show one button per group", "[stat_box][groups]")
{
	GroupedBox   fixture;
	StatBoxModel box = fixture.groupedBox();

	CHECK(nextPage(box.press(0)) == kGroupsPage);

	SECTION("a group shows its stats and assigns points until Back")
	{
		const Page warrior = list("Warrior", 3,
			{ statButton("Strength", "STR", 10), statButton("Constitution", "CON", 10), statButton("Endurance", "END", 10),
				{ "Back" } });
		CHECK(nextPage(box.press(0)) == warrior);
		CHECK(messageText(warrior) == "Warrior\nFree points: 3");

		const PressResult assigned = box.press(1);  // CON
		CHECK(assigned.deltas == std::vector<AvDelta>{ { .actorValue = "Health", .delta = above(kHealthCurve, 1.0) } });
		CHECK(nextPage(assigned) == list("Warrior", 2,
										{ statButton("Strength", "STR", 10), statButton("Constitution", "CON", 11), statButton("Endurance", "END", 10),
											{ "Back" } }));

		// Back goes to the groups, and from there to the first page.
		CHECK(nextPage(box.press(3)) == list("", 2, kGroupsPage.buttons));
		CHECK(nextPage(box.press(4)).buttons == std::vector<Button>{ { "Level Up" }, { "Cancel" } });
		CHECK(fixture.stats.pendingPoints() == 2);
	}

	SECTION("the last point in a group leads back to the first page")
	{
		REQUIRE(std::holds_alternative<Page>(box.press(1).next));  // Mage
		REQUIRE_FALSE(box.press(0).error);
		REQUIRE_FALSE(box.press(0).error);
		const Page last = nextPage(box.press(1));  // WIS

		CHECK(last.buttons == std::vector<Button>{ { "OK" } });
		CHECK(fixture.stats.read(kPlayer, StatId{ "INT" })->accumulated == 2);
		CHECK(fixture.stats.read(kPlayer, StatId{ "WIS" })->accumulated == 1);
	}
}

TEST_CASE("registered stats on the group pages", "[stat_box][groups]")
{
	GroupedBox fixture;

	SECTION("a registered stat that names no group is in its namespace's group")
	{
		REQUIRE(fixture.stats.registerStat(kLuck));
		StatBoxModel box = fixture.groupedBox();

		CHECK(nextPage(box.press(0)).buttons ==
			  std::vector<Button>{ { "Warrior" }, { "Mage" }, { "Thief" }, { "Mod" }, { "Other" }, { "Back" } });
		CHECK(nextPage(box.press(3)) == list("Mod", 3, { statButton("Luck", 5), { "Back" } }));
	}

	SECTION("a registered stat joins the group it names")
	{
		REQUIRE(fixture.stats.registerStat(kMight));
		StatBoxModel box = fixture.groupedBox();
		REQUIRE(nextPage(box.press(0)) == kGroupsPage);

		CHECK(nextPage(box.press(0)).buttons == std::vector<Button>{ statButton("Strength", "STR", 10), statButton("Constitution", "CON", 10),
													statButton("Endurance", "END", 10), statButton("Might", "MGT", 7),
													{ "Back" } });
	}

	SECTION("the group buttons follow the section order")
	{
		REQUIRE(fixture.stats.registerStat(kY));
		REQUIRE(fixture.stats.registerStat(kX));
		StatBoxModel box = fixture.groupedBox();

		CHECK(nextPage(box.press(0)).buttons ==
			  std::vector<Button>{ { "Warrior" }, { "Mage" }, { "Thief" }, { "B" }, { "A" }, { "Other" }, { "Back" } });
	}

	SECTION("a group whose only stat is opted out of free points is not shown")
	{
		REQUIRE(fixture.stats.registerStat(kFate, FreePoints::OptedOut));
		StatBoxModel box = fixture.groupedBox();

		CHECK(messageText(box.page()).ends_with("\n\nFortune\nFate (FAT) 7 (0 / 100 XP)\n\nOther\nCharisma (CHA) 10 (0 / 100 XP)"));
		CHECK(nextPage(box.press(0)) == kGroupsPage);
	}
}

TEST_CASE("the overview fits one page when its lines do", "[stat_box][pages]")
{
	Fixture fixture;

	CHECK(fixture.box(kRoomForAll, 15).page() == overview("", kDefaultStatsLines, { { "OK" } }));

	fixture.stats.onPlayerLevelUp(2);
	CHECK(fixture.box(kRoomForAll, 15).page() == overview("", kDefaultStatsLines, { { "Level Up" }, { "Cancel" } }));
}

TEST_CASE("the overview holds as many whole sections per page as fit", "[stat_box][pages]")
{
	Fixture     fixture;
	const Lines first = onePage({ kWarriorSection, kMageSection });
	const Lines second = onePage({ kThiefSection, kOtherSection });

	SECTION("without pending points every page closes with OK")
	{
		StatBoxModel box = fixture.box(kRoomForAll, 8);

		CHECK(box.page() == overview("Page 1 / 2", first, { { "Next" }, { "OK" } }));
		CHECK(nextPage(box.press(0)) == overview("Page 2 / 2", second, { { "Back" }, { "OK" } }));
		CHECK(nextPage(box.press(0)) == overview("Page 1 / 2", first, { { "Next" }, { "OK" } }));
		REQUIRE(std::holds_alternative<Page>(box.press(0).next));
		CHECK(closes(box.press(1)));
	}

	SECTION("with pending points every page offers Level Up and Cancel")
	{
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(kRoomForAll, 8);

		CHECK(box.page() == overview("Page 1 / 2", first, { { "Level Up" }, { "Next" }, { "Cancel" } }));
		CHECK(nextPage(box.press(1)) == overview("Page 2 / 2", second, { { "Level Up" }, { "Back" }, { "Cancel" } }));
		CHECK(nextPage(box.press(1)) == overview("Page 1 / 2", first, { { "Level Up" }, { "Next" }, { "Cancel" } }));
		REQUIRE(std::holds_alternative<Page>(box.press(1).next));
		CHECK(closes(box.press(2)));
		CHECK(fixture.stats.pendingPoints() == 3);
	}
}

TEST_CASE("each of several overview pages has its number as the heading", "[stat_box][pages]")
{
	Fixture      fixture;
	StatBoxModel box = fixture.box(kRoomForAll, 7);

	const std::vector<Page> pages = overviewPages(box);

	REQUIRE(pages.size() == 3);
	CHECK(pages[0] == overview("Page 1 / 3", kWarriorSection, { { "Next" }, { "OK" } }));
	CHECK(pages[1] == overview("Page 2 / 3", onePage({ kMageSection, kThiefSection }), { { "Next" }, { "Back" }, { "OK" } }));
	CHECK(pages[2] == overview("Page 3 / 3", kOtherSection, { { "Back" }, { "OK" } }));
}

TEST_CASE("a section exactly as long as a page fills it unsplit", "[stat_box][pages]")
{
	Fixture      fixture;
	StatBoxModel box = fixture.box(kRoomForAll, 4);

	const std::vector<Page> pages = overviewPages(box);

	REQUIRE(pages.size() == 4);
	CHECK(pages[0] == overview("Page 1 / 4", kWarriorSection, { { "Next" }, { "OK" } }));
	CHECK(pages[1] == overview("Page 2 / 4", kMageSection, { { "Next" }, { "Back" }, { "OK" } }));
	CHECK(pages[2] == overview("Page 3 / 4", kThiefSection, { { "Next" }, { "Back" }, { "OK" } }));
	CHECK(pages[3] == overview("Page 4 / 4", kOtherSection, { { "Back" }, { "OK" } }));
}

TEST_CASE("a section longer than a page is spread evenly over pages of its own", "[stat_box][pages]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();
	addEntry(tables, kLuc, "Luck", "Luck", "LUC");
	Fixture fixture(tables);
	REQUIRE(fixture.stats.registerStat(kLuc, FreePoints::OptedOut));
	auto provider = [] {
		std::vector<std::string> lines;
		for (int line = 1; line <= 7; ++line) {
			lines.push_back(std::format("Luck line {}", line));
		}
		return lines;
	};
	REQUIRE(fixture.sections.set("Luck", provider));

	SECTION("7 lines at 4 lines per page take 3, 2 and 2 lines")
	{
		StatBoxModel box = fixture.box(kRoomForAll, 4);

		const std::vector<Page> pages = overviewPages(box);
		REQUIRE(pages.size() == 7);
		CHECK(pages[2].lines == kThiefSection);
		CHECK(messageText(pages[3]) == "Page 4 / 7\nLuck (1 / 3)\nLuck line 1\nLuck line 2\nLuck line 3");
		CHECK(messageText(pages[4]) == "Page 5 / 7\nLuck (2 / 3)\nLuck line 4\nLuck line 5");
		CHECK(messageText(pages[5]) == "Page 6 / 7\nLuck (3 / 3)\nLuck line 6\nLuck line 7");
		CHECK(pages[6] == overview("Page 7 / 7", kOtherSection, { { "Back" }, { "OK" } }));
	}

	SECTION("7 lines at 5 lines per page take 4 and 3 lines")
	{
		StatBoxModel box = fixture.box(kRoomForAll, 5);

		const std::vector<Page> pages = overviewPages(box);
		REQUIRE(pages.size() == 6);
		CHECK(pages[2].lines == kThiefSection);
		CHECK(messageText(pages[3]) == "Page 4 / 6\nLuck (1 / 2)\nLuck line 1\nLuck line 2\nLuck line 3\nLuck line 4");
		CHECK(messageText(pages[4]) == "Page 5 / 6\nLuck (2 / 2)\nLuck line 5\nLuck line 6\nLuck line 7");
		CHECK(pages[5].lines == kOtherSection);
	}
}

TEST_CASE("Back from Level Up returns to the overview page it was opened from", "[stat_box][pages]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box(kRoomForAll, 8);
	const Lines  second = onePage({ kThiefSection, kOtherSection });
	REQUIRE(nextPage(box.press(1)).lines == second);

	REQUIRE(nextPage(box.press(0)) == list("", 3, withBack(kCoreStatButtons)));
	CHECK(nextPage(box.press(8)) == overview("Page 2 / 2", second, { { "Level Up" }, { "Back" }, { "Cancel" } }));

	SECTION("after the last point the box shows the first overview page")
	{
		REQUIRE(std::holds_alternative<Page>(box.press(0).next));
		for (int point = 0; point < 3; ++point) {
			REQUIRE_FALSE(box.press(0).error);
		}

		const Page page = box.page();
		CHECK(page.buttons == std::vector<Button>{ { "Next" }, { "OK" } });
		CHECK(messageText(page).starts_with("Page 1 / 2\nWarrior\nStrength (STR) 13 (0 / 100 XP)\n"));
	}
}

TEST_CASE("pages() gives all pages of what the box shows", "[stat_box][pages]")
{
	Fixture fixture;

	SECTION("an overview on one page")
	{
		StatBoxModel box = fixture.box();

		CHECK(box.pages() == std::vector<Page>{ box.page() });
	}

	SECTION("an overview on several pages, the same from each of them")
	{
		StatBoxModel            box = fixture.box(kRoomForAll, 4);
		const std::vector<Page> pages = box.pages();
		REQUIRE(pages.size() == 4);

		CHECK(pages == overviewPages(box));
		// overviewPages() has led to the last page.
		CHECK(box.page() == pages.back());
		CHECK(box.pages() == pages);
	}

	SECTION("a list on one page")
	{
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(kRoomForAll, 4);
		REQUIRE(std::holds_alternative<Page>(box.press(0).next));

		CHECK(box.pages() == std::vector<Page>{ list("", 3, withBack(kCoreStatButtons)) });
	}

	SECTION("a list on several pages, and a group's list")
	{
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(4, 4);
		REQUIRE(std::holds_alternative<Page>(box.press(0).next));  // Level Up

		const std::vector<Page> groups{ list("Level Up (1 / 2)", 3, { { "Warrior" }, { "Mage" }, { "Next" }, { "Back" } }),
			list("Level Up (2 / 2)", 3, { { "Thief" }, { "Other" }, { "Back" } }) };
		CHECK(box.pages() == groups);
		REQUIRE(nextPage(box.press(2)) == groups.back());
		CHECK(box.pages() == groups);

		const Page thief = nextPage(box.press(0));
		CHECK(box.pages() == std::vector<Page>{ thief });
	}

	SECTION("a group's list on several pages")
	{
		Tables tables = defaultTables();
		tables.stats[StatId{ "INT" }].group = "Warrior";
		Fixture crowded(tables);
		crowded.stats.onPlayerLevelUp(2);
		StatBoxModel box = crowded.box(4);
		REQUIRE(std::holds_alternative<Page>(box.press(0).next));  // Level Up
		const Page first = nextPage(box.press(0));                 // Warrior

		const std::vector<Page> pages = box.pages();
		REQUIRE(pages.size() == 2);
		CHECK(pages[0] == first);
		CHECK(pages[1] == nextPage(box.press(2)));
	}
}

TEST_CASE("fewer than 2 lines per page count as 2", "[stat_box][pages]")
{
	Fixture      fixture;
	StatBoxModel box = fixture.box(kRoomForAll, 1);
	StatBoxModel two = fixture.box(kRoomForAll, 2);

	const std::vector<Page> pages = overviewPages(box);
	CHECK(pages == overviewPages(two));
	CHECK(pages.size() == 8);
	CHECK(pages.front().heading == "Page 1 / 8");
	CHECK(messageText(pages.front()) == "Page 1 / 8\nWarrior (1 / 3)\nStrength (STR) 10 (0 / 100 XP)");
}

TEST_CASE("a group list that does not fit one box is split into pages", "[stat_box][pages][groups]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box(4, 8);
	const Lines  second = onePage({ kThiefSection, kOtherSection });
	REQUIRE(nextPage(box.press(1)).lines == second);

	const Page firstGroups = list("Level Up (1 / 2)", 3, { { "Warrior" }, { "Mage" }, { "Next" }, { "Back" } });
	const Page secondGroups = list("Level Up (2 / 2)", 3, { { "Thief" }, { "Other" }, { "Back" } });
	CHECK(nextPage(box.press(0)) == firstGroups);
	CHECK(nextPage(box.press(2)) == secondGroups);

	SECTION("Back on the second page leads to the first")
	{
		CHECK(nextPage(box.press(2)) == firstGroups);
	}

	SECTION("Back on the first page returns to the overview page it came from")
	{
		REQUIRE(nextPage(box.press(2)) == firstGroups);

		CHECK(nextPage(box.press(3)) == overview("Page 2 / 2", second, { { "Level Up" }, { "Back" }, { "Cancel" } }));
	}

	SECTION("a group opened from the second page returns to it")
	{
		CHECK(nextPage(box.press(0)) ==
			  list("Thief", 3, { statButton("Dexterity", "DEX", 10), statButton("Perception", "PER", 10), { "Back" } }));
		CHECK(nextPage(box.press(2)) == secondGroups);
	}
}

TEST_CASE("a group whose stats do not fit one box is split into pages", "[stat_box][pages][groups]")
{
	Tables tables = defaultTables();
	for (const auto* name : { "Mod:A", "Mod:B", "Mod:C" }) {
		addEntry(tables, StatId{ name }, "Warrior");
	}
	Fixture fixture(tables);
	for (const auto* name : { "Mod:A", "Mod:B", "Mod:C" }) {
		REQUIRE(fixture.stats.registerStat(StatId{ name }));
	}
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel box = fixture.box(4, 8);
	REQUIRE(std::holds_alternative<Page>(box.press(0).next));  // Level Up

	const Page firstWarrior = list("Warrior (1 / 3)", 3,
		{ statButton("Strength", "STR", 10), statButton("Constitution", "CON", 10), { "Next" }, { "Back" } });
	const Page secondWarrior = list("Warrior (2 / 3)", 3,
		{ statButton("Endurance", "END", 10), statButton("A", 7), { "Next" }, { "Back" } });
	CHECK(nextPage(box.press(0)) == firstWarrior);
	CHECK(nextPage(box.press(2)) == secondWarrior);
	CHECK(nextPage(box.press(2)) == list("Warrior (3 / 3)", 3, { statButton("B", 7), statButton("C", 7), { "Back" } }));
	CHECK(nextPage(box.press(2)) == secondWarrior);

	SECTION("a point assigned on the second page stays on it")
	{
		const PressResult assigned = box.press(1);  // Mod:A

		CHECK_FALSE(assigned.error);
		CHECK(nextPage(assigned) == list("Warrior (2 / 3)", 2,
										{ statButton("Endurance", "END", 10), statButton("A", 8), { "Next" }, { "Back" } }));
	}

	SECTION("Back leads to the previous page, then to the group list")
	{
		CHECK(nextPage(box.press(3)) == firstWarrior);
		CHECK(nextPage(box.press(3)).heading == "Level Up (1 / 2)");
	}

	SECTION("the last point from a later page shows the first overview page")
	{
		REQUIRE(nextPage(box.press(2)).heading == "Warrior (3 / 3)");
		for (int point = 0; point < 3; ++point) {
			REQUIRE_FALSE(box.press(0).error);  // Mod:B
		}

		const Page page = box.page();
		CHECK(page.buttons == std::vector<Button>{ { "Next" }, { "OK" } });
		CHECK(messageText(page).starts_with("Page 1 / 3\nWarrior\nStrength (STR) 10 (0 / 100 XP)\n"));
		CHECK(fixture.stats.read(kPlayer, StatId{ "Mod:B" })->accumulated == 3);
	}
}

TEST_CASE("only a stat's button has a row for the list", "[stat_box][rows]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();
	const auto   rowOf = [&tables, &kLuc] {
		Fixture fixture(tables);
		REQUIRE(fixture.stats.registerStat(kLuc));
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box();
		return nextPage(box.press(0)).buttons.at(8).row;
	};

	SECTION("with a display name and a short name")
	{
		addEntry(tables, kLuc, "Luck", "Fortune", "FOR");
		CHECK(rowOf() == StatRow{ .button = "FOR", .detail = { "Fortune", ": 7" } });
	}

	SECTION("without a short name the button has the name without the namespace")
	{
		addEntry(tables, kLuc, "Luck", "Fortune");
		CHECK(rowOf() == StatRow{ .button = "LUC", .detail = { "Fortune", ": 7" } });
	}

	SECTION("without a display name only the value is next to the button")
	{
		addEntry(tables, kLuc, "Luck", std::nullopt, "FOR");
		CHECK(rowOf() == StatRow{ .button = "FOR", .detail = { "", "7" } });
	}

	SECTION("without both")
	{
		addEntry(tables, kLuc, "Luck");
		CHECK(rowOf() == StatRow{ .button = "LUC", .detail = { "", "7" } });
	}

	SECTION("a bracket or a colon in the display name belongs to the name")
	{
		addEntry(tables, kLuc, "Luck", "Luck (old): 3 (x)", "LUC");
		CHECK(rowOf() == StatRow{ .button = "LUC", .detail = { "Luck (old): 3 (x)", ": 7" } });
	}

	SECTION("actions and groups have none")
	{
		Fixture fixture(tables);
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(4, 4);
		const auto   hasRow = [](const Button& button) { return button.row.has_value(); };

		CHECK(std::ranges::none_of(nextPage(box.press(1)).buttons, hasRow));  // the second overview page
		CHECK(std::ranges::none_of(nextPage(box.press(0)).buttons, hasRow));  // the groups
		const Page warrior = nextPage(box.press(0));
		CHECK(std::ranges::count_if(warrior.buttons, hasRow) == 3);
		CHECK_FALSE(hasRow(warrior.buttons.back()));
	}
}

TEST_CASE("a stat whose value cannot be read has a button and a row without it", "[stat_box][rows]")
{
	const StatId kLuc{ "Luck:LUC" };
	Tables       tables = defaultTables();
	addEntry(tables, kLuc, "Luck");
	// The service does not know the player, so it has no value to read.
	StatsService stats(tom::stats::Settings{}, tables, kPlayer);
	REQUIRE(stats.registerStat(kLuc));
	stats.onPlayerLevelUp(2);
	const StatBoxSections sections;
	StatBoxModel          box(stats, tables, sections, StatBoxLayout{ .maxButtons = kRoomForAll, .linesPerPage = kRoomForAllLines });

	const Page page = nextPage(box.press(0));

	CHECK(page.buttons.at(7) == Button{ .text = "Charisma (CHA)", .row = StatRow{ .button = "CHA", .detail = { "Charisma", "" } } });
	CHECK(page.buttons.at(8) == Button{ .text = "LUC", .row = StatRow{ .button = "LUC", .detail = { "", "" } } });
}

TEST_CASE("Escape goes one step back", "[stat_box][pages]")
{
	Fixture    fixture;
	const auto escapes = [](const Page& page) { return page.buttons.at(page.cancelButton).text; };

	SECTION("on every overview page it presses OK")
	{
		StatBoxModel box = fixture.box(4, 4);

		for (const Page& page : overviewPages(box)) {
			CHECK(page.layout == PageLayout::Columns);
			CHECK(escapes(page) == "OK");
		}
	}

	SECTION("with pending points it presses Cancel on every overview page")
	{
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(4, 4);

		for (const Page& page : overviewPages(box)) {
			CHECK(page.layout == PageLayout::Columns);
			CHECK(escapes(page) == "Cancel");
		}
	}

	SECTION("on every page of a list it presses Back and leaves the points pending")
	{
		fixture.stats.onPlayerLevelUp(2);
		StatBoxModel box = fixture.box(4, 4);

		// Level Up, its second page, Thief, and back out with Escape.
		for (const std::size_t button : { 0U, 2U, 0U }) {
			const Page page = nextPage(box.press(button));
			CHECK(page.layout == PageLayout::List);
			CHECK(escapes(page) == "Back");
		}
		CHECK(nextPage(box.press(box.page().cancelButton)).heading == "Level Up (2 / 2)");
		CHECK(nextPage(box.press(box.page().cancelButton)).heading == "Level Up (1 / 2)");
		CHECK(nextPage(box.press(box.page().cancelButton)).heading == "Page 1 / 4");
		CHECK(closes(box.press(box.page().cancelButton)));
		CHECK(fixture.stats.pendingPoints() == 3);
	}
}

TEST_CASE("fewer than 4 buttons count as 4", "[stat_box][pages]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);
	StatBoxModel three = fixture.box(3, 4);
	StatBoxModel four = fixture.box(4, 4);

	const Page second = nextPage(three.press(1));
	CHECK(second == overview("Page 2 / 4", kMageSection, { { "Level Up" }, { "Next" }, { "Back" }, { "Cancel" } }));
	CHECK(second == nextPage(four.press(1)));
	const Page groups = nextPage(three.press(0));
	CHECK(groups.heading == "Level Up (1 / 2)");
	CHECK(groups == nextPage(four.press(0)));
	CHECK(nextPage(three.press(2)) == nextPage(four.press(2)));
}

TEST_CASE("a button counts only on the page the box showed", "[stat_box]")
{
	Fixture      fixture;
	StatBoxModel box = fixture.box();
	const Page   shown = box.page();

	SECTION("on an unchanged page it is pressed")
	{
		CHECK(closes(box.press(0, shown)));
	}

	SECTION("on a page with another heading it is not pressed")
	{
		Page other = shown;
		other.heading = "Page 1 / 2";

		const PressResult result = box.press(0, other);
		CHECK(result.error);
		CHECK(nextPage(result) == shown);
	}

	SECTION("on a page where Escape presses another button it is not pressed")
	{
		Page other = shown;
		other.cancelButton = shown.cancelButton + 1;

		const PressResult result = box.press(0, other);
		CHECK(result.error);
		CHECK(nextPage(result) == shown);
	}

	SECTION("after a level-up behind the open box, OK leads to the page with the new points")
	{
		fixture.stats.onPlayerLevelUp(2);

		const PressResult result = box.press(0, shown);
		CHECK(result.error);
		const Page page = nextPage(result);
		CHECK(page == overview("", kDefaultStatsLines, { { "Level Up" }, { "Cancel" } }));
		CHECK(messageText(nextPage(box.press(0, page))) == "Free points: 3");
	}

	SECTION("a stat button of a page with other values assigns nothing")
	{
		fixture.stats.onPlayerLevelUp(2);
		const Page levelUp = nextPage(box.press(0));
		REQUIRE(fixture.stats.addXp(kPlayer, kStr, 100.0));

		const PressResult result = box.press(0, levelUp);
		CHECK(result.error);
		CHECK(result.deltas.empty());
		CHECK(nextPage(result).buttons.at(0) == statButton("Strength", "STR", 11));
		CHECK(fixture.stats.pendingPoints() == 3);
	}
}

TEST_CASE("a press says what it did to the page", "[stat_box][changes]")
{
	Fixture fixture;
	fixture.stats.onPlayerLevelUp(2);

	SECTION("the overview turns its pages, and Level Up and Back open another list")
	{
		StatBoxModel box = fixture.box(4, 4);

		CHECK(box.press(1).change == PageChange::Turned);  // Next
		CHECK(box.press(2).change == PageChange::Turned);  // Back
		CHECK(box.press(0).change == PageChange::Opened);  // Level Up, the groups
		CHECK(box.press(2).change == PageChange::Turned);  // Next
		CHECK(box.press(2).change == PageChange::Turned);  // Back
		CHECK(box.press(1).change == PageChange::Opened);  // Mage
		CHECK(box.press(2).change == PageChange::Opened);  // Back to the groups
		CHECK(box.press(3).change == PageChange::Opened);  // Back to the overview
	}

	SECTION("a group's list turns its pages")
	{
		Tables tables = defaultTables();
		tables.stats[StatId{ "INT" }].group = "Warrior";
		Fixture crowded(tables);
		crowded.stats.onPlayerLevelUp(2);
		StatBoxModel box = crowded.box(4);
		REQUIRE(box.press(0).change == PageChange::Opened);  // Level Up
		REQUIRE(box.press(0).change == PageChange::Opened);  // Warrior

		CHECK(box.press(2).change == PageChange::Turned);      // Next
		CHECK(box.press(0).change == PageChange::PointSpent);  // stays on the second page
		CHECK(box.press(2).change == PageChange::Turned);      // Back
	}

	SECTION("a point is spent in the list until the last one leads to the overview")
	{
		StatBoxModel box = fixture.box();
		REQUIRE(box.press(0).change == PageChange::Opened);

		CHECK(box.press(0).change == PageChange::PointSpent);
		CHECK(box.press(1).change == PageChange::PointSpent);
		CHECK(box.press(1).change == PageChange::Opened);
	}

	SECTION("a page that changed behind the box is opened")
	{
		StatBoxModel box = fixture.box();
		const Page   levelUp = nextPage(box.press(0));
		fixture.stats.onPlayerLevelUp(3);

		const PressResult result = box.press(0, levelUp);

		CHECK(result.error);
		CHECK(result.change == PageChange::Opened);
		CHECK(box.press(0, nextPage(result)).change == PageChange::PointSpent);
	}

	SECTION("the overview that a claim put in place of a list turns its pages")
	{
		StatBoxModel box = fixture.box(kRoomForAll, 8);
		REQUIRE(box.press(0).change == PageChange::Opened);
		REQUIRE(fixture.stats.claimPointAssignment("Mod:Professions"));

		CHECK(box.press(0).change == PageChange::Turned);  // Next
	}

	SECTION("a claim puts the overview page that the list was opened from in its place")
	{
		StatBoxModel box = fixture.box(kRoomForAll, 8);
		REQUIRE(box.press(1).change == PageChange::Turned);  // Next
		REQUIRE(box.press(0).change == PageChange::Opened);  // Level Up
		REQUIRE(fixture.stats.claimPointAssignment("Mod:Professions"));

		CHECK(box.page().heading == "Page 2 / 2");
		CHECK(box.press(0).change == PageChange::Turned);  // Back
	}

	SECTION("closing the box changes no page")
	{
		StatBoxModel      box = fixture.box();
		const PressResult result = box.press(1);

		CHECK(closes(result));
		CHECK(result.change == PageChange::Unchanged);
	}

	SECTION("a button the page does not have changes nothing")
	{
		const PressResult result = fixture.box().press(2);

		CHECK(result.error);
		CHECK(result.change == PageChange::Unchanged);
	}

	SECTION("a point that the service does not assign changes nothing")
	{
		// The service does not know the player.
		StatsService stats(tom::stats::Settings{}, fixture.boxTables, kPlayer);
		stats.onPlayerLevelUp(2);
		StatBoxModel box(stats, fixture.boxTables, fixture.sections, StatBoxLayout{ .maxButtons = kRoomForAll, .linesPerPage = kRoomForAllLines });
		const Page   levelUp = nextPage(box.press(0));

		const PressResult result = box.press(0);

		CHECK(result.error);
		CHECK(result.change == PageChange::Unchanged);
		CHECK(nextPage(result) == levelUp);
		CHECK(stats.pendingPoints() == 3);
	}
}
