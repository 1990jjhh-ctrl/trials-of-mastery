#include "LevelUpHook.h"

#include "HookSites.h"
#include "LevelUps.h"

#include "tom/stats/core/code_scan.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE). How they were found: docs/stats/PLAN.md, S1.
//
// StatsMenu::ProcessMessage. On a menu update with a level-up pending it
// raises the level (LevelIncrease event), opens the LevelUp menu, then adds
// one perk point.
constexpr REL::ID kStatsMenuProcessMessage{ 52510 };
// Queues the message that opens the LevelUp menu. Takes no arguments.
constexpr REL::ID kShowLevelUpMenu{ 51916 };
// LevelUpMenu::ConfirmLevelUpAttributeCallback::Run: adds the +10 to the
// chosen attribute, then finishes the level-up with
// PlayerSkills::AdvanceLevel(false), which takes the threshold off the XP and
// computes the next threshold.
constexpr REL::ID kConfirmLevelUpAttribute{ 51917 };
// PlayerSkills::AdvanceLevel; logged next to the confirm callback's call
// target, which differs when another plugin redirected that call.
constexpr REL::ID kAdvanceLevel{ 41567 };
// Shows a tutorial message by its number, once per save. Takes only that
// number.
constexpr REL::ID kShowTutorialOnce{ 52692 };

// The IDs above, and those CommonLibSSE-NG looks up for the hook.
constexpr std::array kHookIds{ kStatsMenuProcessMessage, kShowLevelUpMenu, kConfirmLevelUpAttribute, kAdvanceLevel,
	kShowTutorialOnce, library_ids::kPlayerGetSingleton, library_ids::kActorGetLevel };

// mov ecx, 0xFA: the number of the "Leveling Up" tutorial, which
// StatsMenu::ProcessMessage shows right before it raises the level.
constexpr std::array<std::uint8_t, 5> kLevelUpTutorialBytes{ 0xB9, 0xFA, 0x00, 0x00, 0x00 };

// Scan lengths for StatsMenu::ProcessMessage (0x1580 bytes on 1.7.104) and
// the confirm callback (0x115 bytes). They only bound a scan; a match must
// still be unique.
constexpr std::size_t kScanLength = 0x2000;
constexpr std::size_t kConfirmScanLength = 0x140;

// mov rcx, [rax + disp32], which loads the player's PlayerSkills right before
// the call to AdvanceLevel in the confirm callback. disp32 is the offset of
// PlayerCharacter::skills, which differs between runtimes (0x9C0 from 1.7.99
// on), so it is taken from CommonLibSSE-NG's layout at runtime.
constexpr std::array<std::uint8_t, 3> kLoadSkillsOpcode{ 0x48, 0x8B, 0x88 };
using LoadSkillsBytes = std::array<std::uint8_t, kLoadSkillsOpcode.size() + sizeof(std::uint32_t)>;

using AdvanceLevel = void (*)(RE::PlayerCharacter::PlayerSkills*, bool);
// The confirm callback's call to AdvanceLevel, and its target at install time.
std::uintptr_t g_advanceLevelCall = 0;
AdvanceLevel   g_advanceLevel = nullptr;

using ShowLevelUpMenu = void (*)();
using ShowTutorialOnce = void (*)(std::int32_t);
// The targets of the two replaced calls. Set before the calls are patched.
ShowLevelUpMenu  g_showLevelUpMenu = nullptr;
ShowTutorialOnce g_showTutorialOnce = nullptr;
// Set once both calls are written. Until then, the replacements only call
// these targets, so a hook installed in part leaves the level-up vanilla.
std::atomic<bool> g_installed{ false };

// The bytes of mov rcx, [rax + offset of PlayerCharacter::skills] on this
// runtime, measured on the player singleton. Empty before the player exists.
std::optional<LoadSkillsBytes> loadSkillsBytes()
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player == nullptr) {
		return std::nullopt;
	}
	const auto      skillsAt = reinterpret_cast<std::uintptr_t>(&player->GetPlayerRuntimeData().skills);
	const auto      offset = static_cast<std::uint32_t>(skillsAt - reinterpret_cast<std::uintptr_t>(player));
	LoadSkillsBytes bytes{};
	std::memcpy(bytes.data(), kLoadSkillsOpcode.data(), kLoadSkillsOpcode.size());
	std::memcpy(bytes.data() + kLoadSkillsOpcode.size(), &offset, sizeof(offset));
	return bytes;
}

std::string playerState()
{
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (player == nullptr) {
		return "no player";
	}
	const auto* skills = player->GetPlayerRuntimeData().skills;
	if (skills == nullptr || skills->data == nullptr) {
		return "no player skills";
	}
	auto* values = player->AsActorValueOwner();
	return std::format(
		"level {}, perk points {}, XP {:.1f}/{:.1f}, base Health {:.0f}, Magicka {:.0f}, Stamina {:.0f}, "
		"carry weight {:.0f}",
		player->GetLevel(), player->GetGameStatsData().perkCount, skills->data->xp, skills->data->levelThreshold,
		values->GetBaseActorValue(RE::ActorValue::kHealth), values->GetBaseActorValue(RE::ActorValue::kMagicka),
		values->GetBaseActorValue(RE::ActorValue::kStamina), values->GetActorValue(RE::ActorValue::kCarryWeight));
}

// The confirm callback's current AdvanceLevel target. It is read again on every
// level-up, so a plugin that redirects that call after kDataLoaded is still
// followed. If the call is no longer an E8 call, the install-time target is
// used.
AdvanceLevel currentAdvanceLevel()
{
	const auto target = nearCallTarget(codeAt(g_advanceLevelCall, kNearCallLength), g_advanceLevelCall);
	if (!target) {
		SKSE::log::warn("The confirm callback's AdvanceLevel call at {:#x} is no longer a call; using {:#x}",
			g_advanceLevelCall, reinterpret_cast<std::uintptr_t>(g_advanceLevel));
		return g_advanceLevel;
	}
	return reinterpret_cast<AdvanceLevel>(*target);
}

// Replaces the call that opens the LevelUp menu. The level and the perk point
// are the skills menu's own work around this call; what is left is the part of
// the confirm callback that comes after the +10. Then the level-up counts
// (LevelUps.h): this is the only place that counts one (ST-18).
void finishLevelUp()
{
	if (!g_installed) {
		g_showLevelUpMenu();
		return;
	}
	auto*              player = RE::PlayerCharacter::GetSingleton();
	auto*              skills = player->GetPlayerRuntimeData().skills;
	const std::int32_t level = player->GetLevel();
	SKSE::log::info("LevelUp menu suppressed on thread {}: {}", REX::W32::GetCurrentThreadId(), playerState());
	currentAdvanceLevel()(skills, false);
	// The skills menu checks the same at its next update to run the next
	// level-up (S1 result).
	const bool anotherPending = skills->CanLevelUp();
	SKSE::log::info("Level-up finished without the attribute reward: {}{}", playerState(),
		anotherPending ? "; the XP covers another level-up" : "");
	handlePlayerLevelUp(level, anotherPending);
}

class Diagnostics final :
    public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
    public RE::BSTEventSink<RE::LevelIncrease::Event>
{
public:
	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
	{
		if (event == nullptr) {
			return RE::BSEventNotifyControl::kContinue;
		}
		const std::string_view name{ event->menuName.c_str() };
		if (name == RE::StatsMenu::MENU_NAME || name == RE::LevelUpMenu::MENU_NAME) {
			SKSE::log::info("{} {} on thread {}: {}", name, event->opening ? "opened" : "closed",
				REX::W32::GetCurrentThreadId(), playerState());
		}
		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event* event,
		RE::BSTEventSource<RE::LevelIncrease::Event>*) override
	{
		if (event != nullptr) {
			SKSE::log::info("LevelIncrease event, new level {} on thread {} (not counted, ST-18): {}", event->newLevel,
				REX::W32::GetCurrentThreadId(), playerState());
		}
		return RE::BSEventNotifyControl::kContinue;
	}
};

Diagnostics g_diagnostics;

// Replaces the call that shows the "Leveling Up" tutorial, which asks the
// player to choose Health, Magicka or Stamina.
void skipLevelUpTutorial(std::int32_t tutorial)
{
	if (!g_installed) {
		g_showTutorialOnce(tutorial);
		return;
	}
	SKSE::log::info("\"Leveling Up\" tutorial skipped on thread {}", REX::W32::GetCurrentThreadId());
}

// The function's address, which kHookIds or a list of its caller's checked.
std::uintptr_t addressOf(const AddressLookup& ids, REL::ID id)
{
	return ids.find(id).value_or(0);
}

// The calls in StatsMenu::ProcessMessage to the function.
std::vector<std::uintptr_t> findMenuCallsTo(const AddressLookup& ids, REL::ID function)
{
	const auto                  begin = addressOf(ids, kStatsMenuProcessMessage);
	std::vector<std::uintptr_t> calls;
	for (const auto offset : findCallsTo(codeAt(begin, kScanLength), begin, addressOf(ids, function))) {
		calls.push_back(begin + offset);
	}
	return calls;
}

// The call that shows the level-up tutorial in StatsMenu::ProcessMessage: the
// only call to kShowTutorialOnce there that loads kLevelUpTutorialBytes first.
std::optional<std::uintptr_t> findLevelUpTutorialCall(const AddressLookup& ids)
{
	std::optional<std::uintptr_t> found;
	for (const auto at : findMenuCallsTo(ids, kShowTutorialOnce)) {
		const auto* before = reinterpret_cast<const std::uint8_t*>(at - kLevelUpTutorialBytes.size());
		if (std::memcmp(before, kLevelUpTutorialBytes.data(), kLevelUpTutorialBytes.size()) != 0) {
			continue;
		}
		if (found) {
			return std::nullopt;
		}
		found = at;
	}
	return found;
}

// The calls the hook needs; the last two are replaced.
struct LevelUpSites
{
	std::uintptr_t advanceLevel = 0;
	std::uintptr_t showMenu = 0;
	std::uintptr_t showTutorial = 0;
};

// Finds the calls, or logs which one is not as expected.
std::optional<LevelUpSites> findSites(const AddressLookup& ids)
{
	const auto pattern = loadSkillsBytes();
	if (!pattern) {
		SKSE::log::error("No player yet, so the AdvanceLevel call cannot be located");
		return std::nullopt;
	}
	const auto confirm = addressOf(ids, kConfirmLevelUpAttribute);
	const auto advanceCall = findCallAfter(codeAt(confirm, kConfirmScanLength), confirm, *pattern);
	if (!advanceCall) {
		SKSE::log::error("AdvanceLevel call not found in the LevelUp confirm callback");
		return std::nullopt;
	}
	const auto menuCalls = findMenuCallsTo(ids, kShowLevelUpMenu);
	if (menuCalls.size() != 1) {
		SKSE::log::error("Expected one call that opens the LevelUp menu in StatsMenu::ProcessMessage, found {}",
			menuCalls.size());
		return std::nullopt;
	}
	const auto tutorialCall = findLevelUpTutorialCall(ids);
	if (!tutorialCall) {
		SKSE::log::error("Level-up tutorial call not found in StatsMenu::ProcessMessage");
		return std::nullopt;
	}
	// Through the confirm callback's own call, so a plugin that redirected it
	// (Experience does) still finishes the level-up its way.
	g_advanceLevel = reinterpret_cast<AdvanceLevel>(advanceCall->target);
	return LevelUpSites{ .advanceLevel = confirm + advanceCall->offset,
		.showMenu = menuCalls.front(),
		.showTutorial = *tutorialCall };
}

// Checks the trampoline and replaces the two calls; false, logged, if one of
// them cannot be written.
bool writeHook(const LevelUpSites& sites, std::uintptr_t function)
{
	auto&      trampoline = SKSE::GetTrampoline();
	const auto room = checkTrampoline(trampoline, 2 * kNearCallJumpSize,
		std::array{ sites.showMenu + kNearCallLength, sites.showTutorial + kNearCallLength });
	if (!room) {
		SKSE::log::error("Level-up hook: {}", room.error());
		return false;
	}
	if (!writeNearCall(trampoline, sites.showMenu, reinterpret_cast<std::uintptr_t>(&finishLevelUp))) {
		SKSE::log::error("The call that opens the LevelUp menu at StatsMenu::ProcessMessage + {:#x} could not be written",
			sites.showMenu - function);
		return false;
	}
	if (!writeNearCall(trampoline, sites.showTutorial, reinterpret_cast<std::uintptr_t>(&skipLevelUpTutorial))) {
		SKSE::log::error(
			"The level-up tutorial call at StatsMenu::ProcessMessage + {:#x} could not be written; the hooked LevelUp "
			"menu call only opens the vanilla menu",
			sites.showTutorial - function);
		return false;
	}
	return true;
}

// Registers the diagnostics' two sinks, each if its IDs are there.
void registerMenuDiagnostics(const AddressLookup& ids)
{
	const auto known = ids.requireWithSink(
		std::array{ library_ids::kUiGetSingleton, library_ids::kPlayerGetSingleton, library_ids::kActorGetLevel });
	auto* const ui = known ? RE::UI::GetSingleton() : nullptr;
	if (ui == nullptr) {
		SKSE::log::warn("Level-up diagnostics: {}; the menus are not logged", known ? "the game has no UI" : known.error());
		return;
	}
	ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_diagnostics);
}

void registerLevelIncreaseDiagnostics(const AddressLookup& ids)
{
	const auto  known = ids.requireWithSink(std::array{ library_ids::kLevelIncreaseGetEventSource,
		library_ids::kPlayerGetSingleton, library_ids::kActorGetLevel });
	auto* const source = known ? RE::LevelIncrease::GetEventSource() : nullptr;
	if (source == nullptr) {
		SKSE::log::warn("Level-up diagnostics: {}; LevelIncrease events are not logged",
			known ? "the game has no source of LevelIncrease events" : known.error());
		return;
	}
	source->AddEventSink(&g_diagnostics);
}
}

bool installLevelUpHook(const AddressLookup& ids)
{
	if (const auto known = ids.require(kHookIds); !known) {
		SKSE::log::error("Level-up hook: {}", known.error());
		return false;
	}
	const auto sites = findSites(ids);
	if (!sites) {
		return false;
	}
	g_advanceLevelCall = sites->advanceLevel;
	g_showLevelUpMenu = reinterpret_cast<ShowLevelUpMenu>(addressOf(ids, kShowLevelUpMenu));
	g_showTutorialOnce = reinterpret_cast<ShowTutorialOnce>(addressOf(ids, kShowTutorialOnce));
	SKSE::log::info("Confirm callback calls AdvanceLevel at {:#x} -> {:#x} (PlayerSkills::AdvanceLevel is {:#x})",
		sites->advanceLevel, reinterpret_cast<std::uintptr_t>(g_advanceLevel), addressOf(ids, kAdvanceLevel));

	const auto function = addressOf(ids, kStatsMenuProcessMessage);
	if (!writeHook(*sites, function)) {
		return false;
	}
	g_installed = true;
	SKSE::log::info("LevelUp menu replaced at StatsMenu::ProcessMessage + {:#x}, its tutorial at + {:#x}",
		sites->showMenu - function, sites->showTutorial - function);
	return true;
}

void registerLevelUpDiagnostics(const AddressLookup& ids)
{
	registerMenuDiagnostics(ids);
	registerLevelIncreaseDiagnostics(ids);
}
}
