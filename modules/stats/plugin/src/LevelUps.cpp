#include "LevelUps.h"

#include "HookSites.h"
#include "LevelUpHook.h"
#include "Serialization.h"
#include "Service.h"
#include "StatBox.h"
#include "TestHooks.h"

#include "tom/stats/core/level_up_batch.h"
#include "tom/stats/core/stats_service.h"

#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
namespace
{
// What one level-up did in the service, copied out of withService().
struct LevelUpGranted
{
	std::int32_t points = 0;
	std::int32_t pending = 0;
	std::int32_t n = 0;
	bool         advanced = false;
	bool         advancingClaimed = false;
	bool         playerHasStats = false;
};

// The level-ups since the last stat box. The skills menu runs them, but the
// lock does not rely on that: it guards only the batch, and nothing calls the
// service or the game while holding it.
std::mutex   g_batchMutex;
LevelUpBatch g_batch;

std::string levelsText(const std::vector<std::int32_t>& levels)
{
	if (levels.size() == 1) {
		return std::format("level {}", levels.front());
	}
	return std::format("levels {} to {}", levels.front(), levels.back());
}

std::string advanceText(const LevelUpGranted& granted)
{
	if (granted.advanced && !granted.playerHasStats) {
		return std::format("a multiple of N {}, but the player has no stats yet to advance", granted.n);
	}
	if (granted.advanced) {
		return std::format("advanced every stat (a multiple of N {})", granted.n);
	}
	if (granted.advancingClaimed) {
		return "no advance, another module claims advancing";
	}
	return std::format("no advance (not a multiple of N {})", granted.n);
}

// A batch the skills menu left open: the last level-up said another one was
// pending, but the menu closed before running it. As long as it stays open, the
// menu runs that level-up at its next update: apart from the XP, what it checks
// first (52510 + 0xF7F to 0xFEB on 1.7.104: which perk trees it shows, whether
// it has finished opening, the sleep that Survival Mode asks for and that no
// LevelUp menu is opening) stays as it was at the last level-up until it
// closes. So this takes a player who closes the menu between two level-ups, or
// a plugin that takes XP away there.
// The stat box then opens as the menu closes, for the level-ups so far. A
// level-up that is still due runs, and opens the box again, the next time the
// skills menu opens.
class SkillsMenuClose final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
	{
		if (event == nullptr || event->opening || std::string_view{ event->menuName.c_str() } != RE::StatsMenu::MENU_NAME) {
			return RE::BSEventNotifyControl::kContinue;
		}
		std::vector<std::int32_t> dropped;
		{
			const std::scoped_lock lock(g_batchMutex);
			dropped = g_batch.drop();
		}
		if (!dropped.empty()) {
			SKSE::log::info(
				"The skills menu closed on thread {} with {} level-up(s) ({}) waiting for one that did not come; "
				"the stat box opens for them now",
				REX::W32::GetCurrentThreadId(), dropped.size(), levelsText(dropped));
			openStatBox("level-up");
		}
		return RE::BSEventNotifyControl::kContinue;
	}
};

SkillsMenuClose g_skillsMenuClose;

// Registers the sink above; false, logged, if it cannot be.
bool registerSkillsMenuClose(const AddressLookup& ids)
{
	const auto  known = ids.requireWithSink(std::array{ library_ids::kUiGetSingleton });
	auto* const ui = known ? RE::UI::GetSingleton() : nullptr;
	if (ui == nullptr) {
		SKSE::log::error("Level-up hook: {}", known ? "the game has no UI" : known.error());
		return false;
	}
	ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_skillsMenuClose);
	return true;
}
}

void installLevelUpHandling(const AddressLookup& ids)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn(
			"No stats service on thread {}: the vanilla LevelUp menu is not replaced; level-ups keep the vanilla "
			"reward, grant no free stat points and advance no stats this session",
			thread);
		return;
	}
	// The sink first, so that the hook never runs without it. If the hook then
	// cannot be installed, the sink finds no level-ups and does nothing.
	if (!registerSkillsMenuClose(ids) || !installLevelUpHook(ids)) {
		SKSE::log::error(
			"The vanilla LevelUp menu is not replaced: level-ups keep the vanilla reward, grant no free stat points "
			"and advance no stats this session");
		return;
	}
	SKSE::log::info("Level-ups grant free stat points; installed on thread {}", thread);
}

void handlePlayerLevelUp(std::int32_t level, bool anotherPending)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	// Advancing leaves the effective stats as they are and free points stay
	// pending, so a level-up gives no AvDeltas to apply (AvApplier.h).
	const auto granted = withService([level](StatsService& service) {
		const std::int32_t before = service.pendingPoints();
		const bool         advances = service.advancesAt(level);
		service.onPlayerLevelUp(level);
		return LevelUpGranted{ .points = service.pendingPoints() - before,
			.pending = service.pendingPoints(),
			.n = service.n(),
			.advanced = advances,
			.advancingClaimed = service.advancingClaimed(),
			.playerHasStats = service.hasActor(service.player()) };
	});
	if (granted) {
		SKSE::log::info("Level-up to level {} on thread {}: +{} free points, {} pending; {}", level, thread,
			granted->points, granted->pending, advanceText(*granted));
		if (keepsStatsRecord()) {
			SKSE::log::warn("Level-up to level {}: the save's STAT record is kept, so these points are not saved",
				level);
		}
		testLogPlayer("level-up");
	} else {
		SKSE::log::warn("Level-up to level {} on thread {} grants no free points: there is no stats service", level,
			thread);
	}

	std::optional<std::vector<std::int32_t>> complete;
	{
		const std::scoped_lock lock(g_batchMutex);
		complete = g_batch.add(level, anotherPending || testHoldsLevelUps());
	}
	if (!complete) {
		SKSE::log::info("Level-up to level {}: another level-up is pending, the stat box waits for the last", level);
		return;
	}
	if (!granted) {
		return;
	}
	// The moment the vanilla LevelUp menu would open, after the last of
	// consecutive level-ups (ST-19). The perk point of the last level-up
	// follows right after this, in the skills menu's own code.
	SKSE::log::info("Stat box: due after {} level-up(s) ({})", complete->size(), levelsText(*complete));
	openStatBox("level-up");
}
}
