// The test boxes of testRegisterMenuKeys() (TestHooks.h), built only with
// TOM_STATS_TEST_HOOKS.

#include "LevelUps.h"
#include "MessageBox.h"
#include "StatMenu.h"
#include "TestHooks.h"

#include "tom/stats/core/config/settings.h"
#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/stat_box_model.h"
#include "tom/stats/core/stat_box_sections.h"
#include "tom/stats/core/stats_service.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace tom::stats
{
namespace
{
constexpr ActorId kTestPlayer = 1;

// DirectInput key codes, as the game's events carry them.
constexpr std::uint32_t kKeyFirstBox = 2;  // 1, then 2 to 8
constexpr std::uint32_t kKeyTwice = 22;    // U
constexpr std::uint32_t kKeyMessage = 49;  // N
constexpr std::uint32_t kKeyHide = 35;     // H
constexpr std::uint32_t kKeyLevelUp = 38;  // L

// The most the stat menu shows (Stats plan, assumption 21 and U4).
constexpr StatBoxLayout kMenuLayout{ .maxButtons = 15, .linesPerPage = 20 };
constexpr StatBoxLayout kDefaultLayout{ .maxButtons = 15, .linesPerPage = 15 };

struct TestStat
{
	std::string                id;
	std::string                group;
	std::optional<std::string> name = std::nullopt;
	std::optional<std::string> shortName = std::nullopt;
	FreePoints                 freePoints = FreePoints::Granted;
	StatValue                  value{ .base = 10 };
};

// A box: the eight core stats with their shipped names, and more.
struct TestBoxContent
{
	std::vector<TestStat> stats = {};
	StatBoxLayout         layout = kDefaultLayout;
	std::int32_t          points = 5;
	// The lines of a section that a module fills in (ST-26), by its namespace.
	std::string              providedGroup = {};
	std::vector<std::string> providedLines = {};
};

// "123K (999K / 1.64M XP)", close to the widest value there is.
constexpr StatValue kWideValue{ .base = 123400, .accumulated = 0, .active = 14, .xp = 999900.0 };

// Adds count stats like "Extra 3" to the group.
void addStats(TestBoxContent& box, const std::string& group, int count, FreePoints freePoints)
{
	for (int i = 1; i <= count; ++i) {
		box.stats.push_back({ .id = std::format("{}:{}", group, i),
			.group = group,
			.name = std::format("{} {}", group, i),
			.shortName = std::format("{}{}", group.substr(0, 1), i),
			.freePoints = freePoints });
	}
}

// 2: three overview pages, of 15, 14 and 2 lines, each with a heading, and a
// stat without a display name.
TestBoxContent pagedOverview()
{
	TestBoxContent box;
	box.stats.push_back({ .id = "Luck:LUC", .group = "Luck" });
	addStats(box, "Extra", 13, FreePoints::OptedOut);
	return box;
}

// 3: names that widen both panels and still fit.
TestBoxContent longNames()
{
	TestBoxContent box{ .layout = kMenuLayout };
	for (int i = 1; i <= 3; ++i) {
		box.stats.push_back({ .id = std::format("Long:{}", i),
			.group = "Long",
			.name = std::format("Widerstandsfähigkeit gegen große Überraschungen und Hinterhalte Nr. {}", i),
			.shortName = std::format("WGÜ{}", i),
			.value = kWideValue });
	}
	return box;
}

// 4: names, also one with a bracket and a colon, a short name and a line of
// another module, each too wide for the widest panel.
TestBoxContent tooLongNames()
{
	TestBoxContent box{ .layout = kMenuLayout };
	box.stats.push_back({ .id = "Long:1",
		.group = "Long",
		.name = "Widerstandsfähigkeit gegen große Überraschungen und Hinterhalte aller Art, bei Tag und bei Nacht, im Wald "
				"und auf dem Wasser",
		.shortName = "LONGSHORTNAMEOFASTAT",
		.value = kWideValue });
	box.stats.push_back({ .id = "Long:2",
		.group = "Long",
		.name = "Atem (unter Wasser): Tauchen, Schwimmen und Anhalten der Luft in kaltem, warmem und salzigem Wasser, auch "
				"bei Nacht",
		.shortName = "ATM",
		.value = kWideValue });
	box.stats.push_back({ .id = "Told:1", .group = "Told", .name = "Told", .shortName = "TLD" });
	box.providedGroup = "Told";
	box.providedLines = {
		"A line that another module fills in, which is one text and much too long for the widest panel, so that "
		"its end is lost, with its value: +1 %"
	};
	return box;
}

// 5: as much as fits: 20 lines on three of four pages, and 14 rows and "Back".
TestBoxContent fullPages()
{
	TestBoxContent box{ .layout = kMenuLayout };
	addStats(box, "Test", 6, FreePoints::Granted);
	addStats(box, "More", 19, FreePoints::OptedOut);
	addStats(box, "Extra", 19, FreePoints::OptedOut);
	return box;
}

// 6: a list of groups; Warrior has two pages, of 9 and 8 rows, with a heading.
TestBoxContent groupLists()
{
	TestBoxContent box{ .layout = kMenuLayout };
	for (int i = 1; i <= 14; ++i) {
		box.stats.push_back({ .id = std::format("Test:{}", i),
			.group = "Warrior",
			.name = std::format("Warrior stat {}", i),
			.shortName = std::format("W{}", i) });
	}
	return box;
}

TestBoxContent testBoxContent(std::size_t number)
{
	switch (number) {
	case 2:
		return pagedOverview();
	case 3:
		return longNames();
	case 4:
		return tooLongNames();
	case 5:
		return fullPages();
	case 6:
		return groupLists();
	case 7:
		// The shortest pages: an overview of 2 lines per page, and lists of one
		// row behind a paged list of the groups.
		return { .layout = { .maxButtons = 4, .linesPerPage = 2 } };
	case 8:
		// No free points: "OK" alone.
		return { .points = 0 };
	default:
		// The shipped stats: one overview page without a heading, and 8 rows.
		return {};
	}
}
constexpr std::size_t kTestBoxes = 8;

Tables testTables(const TestBoxContent& content)
{
	constexpr std::array<std::array<std::string_view, 3>, 8> coreStats{ { { "STR", "Strength", "Warrior" },
		{ "CON", "Constitution", "Warrior" }, { "END", "Endurance", "Warrior" }, { "INT", "Intelligence", "Mage" },
		{ "WIS", "Wisdom", "Mage" }, { "DEX", "Dexterity", "Thief" }, { "PER", "Perception", "Thief" },
		{ "CHA", "Charisma", "Other" } } };

	Tables     tables;
	const auto add = [&](const TestStat& stat) {
		auto& entry = tables.stats[StatId{ stat.id }];
		entry.group = stat.group;
		entry.displayName = stat.name;
		entry.shortName = stat.shortName;
		entry.defaultBase = stat.value.base;
	};
	for (const auto& [id, name, group] : coreStats) {
		add({ .id = std::string(id), .group = std::string(group), .name = std::string(name), .shortName = std::string(id) });
	}
	for (const auto& stat : content.stats) {
		add(stat);
	}
	tables.statGroups = { "Warrior", "Mage", "Thief", "Other" };
	return tables;
}

// A box while it is open; its callbacks own it.
class TestBox
{
public:
	TestBox(std::size_t number, const TestBoxContent& content) :
		number_(number),
		tables_(testTables(content)),
		service_(Settings{}, tables_, kTestPlayer)
	{
		check(service_.addActor(kTestPlayer, ""));
		for (const auto& stat : content.stats) {
			const StatId id{ stat.id };
			check(service_.registerStat(id, stat.freePoints));
			check(service_.setValues(kTestPlayer, id, stat.value));
		}
		check(service_.restorePendingPoints(content.points));
		if (!content.providedGroup.empty()) {
			(void)sections_.set(content.providedGroup, [lines = content.providedLines] { return lines; });
		}
		model_.emplace(service_, tables_, sections_, content.layout);
	}

	TestBox(const TestBox&) = delete;
	TestBox& operator=(const TestBox&) = delete;
	~TestBox() = default;

	[[nodiscard]] std::size_t  number() const { return number_; }
	[[nodiscard]] std::int32_t points() const { return service_.pendingPoints(); }
	StatBoxModel&              model() { return *model_; }

private:
	template <class Result>
	static void check(const Result& result)
	{
		if (!result) {
			SKSE::log::error("Test menu: a test box is not as it should be: {}", result.error().message);
		}
	}

	std::size_t                 number_;
	Tables                      tables_;
	StatsService                service_;
	StatBoxSections             sections_;
	std::optional<StatBoxModel> model_;
};

void queueMessageBox(std::string_view text)
{
	const bool shown = showMessageBox({ .name = "Test message", .text = std::string(text), .buttons = { "OK" } },
		[](std::size_t /*button*/) {});
	SKSE::log::info("Test menu: a message box {}", shown ? "queued" : "not queued");
}

void showBox(const std::shared_ptr<TestBox>& box, Page page, PageChange change);

void pressed(const std::shared_ptr<TestBox>& box, std::size_t button)
{
	auto result = box->model().press(button);
	if (result.error) {
		SKSE::log::warn("Test menu: box {}: {}", box->number(), result.error->message);
	}
	SKSE::log::info("Test menu: box {}: pressed is called with button {}; {} free points", box->number(), button,
		box->points());
	if (auto* const page = std::get_if<Page>(&result.next)) {
		showBox(box, std::move(*page), result.change);
	}
}

void showBox(const std::shared_ptr<TestBox>& box, Page page, PageChange change)
{
	MenuCallbacks callbacks{
		.pressed = [box](std::size_t button) { pressed(box, button); },
		.failed =
			[box] {
				SKSE::log::info("Test menu: box {}: failed is called, the menu is {}", box->number(),
					statMenuOpen() ? "open" : "not open");
				queueMessageBox("The stat menu cannot be used.");
			},
		.closed =
			[box] {
				SKSE::log::info("Test menu: box {}: closed is called, the menu is {}", box->number(),
					statMenuOpen() ? "open" : "not open");
			},
	};
	const bool taken = showStatMenu({ .page = std::move(page), .all = box->model().pages(), .change = change },
		std::move(callbacks));
	SKSE::log::info("Test menu: box {}: a view {}; the menu is {}", box->number(), taken ? "taken" : "refused",
		statMenuOpen() ? "open" : "not open");
}

void openBox(std::size_t number)
{
	const auto box = std::make_shared<TestBox>(number, testBoxContent(number));
	showBox(box, box->model().page(), PageChange::Opened);
}

// What the level-up hook does after the last of consecutive level-ups. The
// player's level stays, so each one is a level-up to the same level.
void raiseLevelUp()
{
	const auto level = RE::PlayerCharacter::GetSingleton()->GetLevel() + 1;
	SKSE::log::info("Test menu: a level-up to level {} while the stat menu is {}", level, statMenuOpen() ? "open" : "closed");
	handlePlayerLevelUp(level, false);
}

void onKey(std::uint32_t key)
{
	if (key >= kKeyFirstBox && key < kKeyFirstBox + kTestBoxes) {
		openBox(key - kKeyFirstBox + 1);
	} else if (key == kKeyTwice) {
		openBox(1);
		openBox(2);
	} else if (key == kKeyMessage) {
		queueMessageBox("A message box of the game.");
	} else if (key == kKeyLevelUp) {
		raiseLevelUp();
	} else if (key == kKeyHide && statMenuOpen()) {
		SKSE::log::info("Test menu: the game is asked to hide the menu");
		RE::UIMessageQueue::GetSingleton()->AddMessage(kStatMenuName, RE::UI_MESSAGE_TYPE::kHide, nullptr);
	}
}

// Nothing may escape into the game.
void tryKey(std::uint32_t key)
{
	try {
		onKey(key);
	} catch (const std::exception& error) {
		SKSE::log::error("Test menu: key {} failed: {}", key, error.what());
	}
}

class TestMenuSinks final :
    public RE::BSTEventSink<RE::InputEvent*>,
    public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override
	{
		const RE::InputEvent* event = events != nullptr ? *events : nullptr;
		for (; event != nullptr; event = event->next) {
			const auto* const button = event->AsButtonEvent();
			if (button != nullptr && button->IsDown() && button->GetDevice() == RE::INPUT_DEVICE::kKeyboard && listens()) {
				tryKey(button->GetIDCode());
			}
		}
		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
	{
		auto* const ui = RE::UI::GetSingleton();
		if (event != nullptr && std::string_view{ event->menuName.c_str() } == kStatMenuName) {
			SKSE::log::info("Test menu: the game {} the menu on thread {}; paused {}, modal {}, skills menu {}",
				event->opening ? "opened" : "closed", REX::W32::GetCurrentThreadId(), ui->GameIsPaused(), ui->modal,
				ui->IsMenuOpen(RE::StatsMenu::MENU_NAME) ? "open" : "closed");
		}
		return RE::BSEventNotifyControl::kContinue;
	}

private:
	static bool listens() { return statMenuOpen() || RE::UI::GetSingleton()->IsMenuOpen(RE::StatsMenu::MENU_NAME); }
};

TestMenuSinks g_sinks;
}

void testRegisterMenuKeys()
{
	RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(&g_sinks);
	RE::BSInputDeviceManager::GetSingleton()->AddEventSink<RE::InputEvent*>(&g_sinks);
	SKSE::log::info("Test menu: the keys 1 to {}, U, N, H and L work in the skills menu and the stat menu", kTestBoxes);
}
}
