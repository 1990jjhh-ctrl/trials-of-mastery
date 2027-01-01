// The test hooks of TestHooks.h, built only with TOM_STATS_TEST_HOOKS.

#include "TestHooks.h"

#include "AvApplier.h"
#include "CsfSkills.h"
#include "HookSites.h"
#include "MessageBox.h"
#include "Service.h"
#include "StatMenu.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/kept_record.h"
#include "tom/stats/core/stat_box_key.h"
#include "tom/stats/core/stat_registry.h"
#include "tom/stats/core/stats_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace tom::stats
{
namespace
{
// While this file exists, every load sets the test change below.
const std::filesystem::path kTestChangeFile{ "Data/SKSE/Plugins/trials-of-mastery-stats-test-change.txt" };

// While this file exists, every save writes the service's STAT record with a
// newer record version.
const std::filesystem::path kTestNewerFile{ "Data/SKSE/Plugins/trials-of-mastery-stats-test-newer.txt" };

// While this file exists, closing a menu runs its CSF commands once for each
// change of the file.
const std::filesystem::path kTestCsfFile{ "Data/SKSE/Plugins/trials-of-mastery-stats-test-csf.txt" };

// The failed hook installs to force, read once at plugin load (TestHooks.h).
const std::filesystem::path kTestFailFile{ "Data/SKSE/Plugins/trials-of-mastery-stats-test-fail.txt" };

// The key of the test's base adjustment and modifier, as another module's
// key would be.
const std::string kTestKey{ "TrialsOfMasteryStatsTest:G2" };

const StatId kStr{ "STR" };
const StatId kDex{ "DEX" };
const StatId kCon{ "CON" };
const StatId kEnd{ "END" };

// What the test change did, for the log.
struct TestChange
{
	AvDeltasByActor          deltas;
	std::vector<std::string> errors;
};

void record(TestChange& change, ActorId actor, const std::expected<std::vector<AvDelta>, Error>& result,
	std::string_view step)
{
	if (!result) {
		change.errors.push_back(std::format("{}: {}", step, result.error().message));
		return;
	}
	auto& deltas = change.deltas[actor];
	deltas.insert(deltas.end(), result->begin(), result->end());
}

void record(TestChange& change, const std::expected<void, Error>& result, std::string_view step)
{
	if (!result) {
		change.errors.push_back(std::format("{}: {}", step, result.error().message));
	}
}

// Each step sets a value, so applying the change again at the next load
// changes nothing.
TestChange applyTestChange(StatsService& service)
{
	TestChange    change;
	const ActorId player = service.player();
	record(change, player, service.setBaseAdjustment(player, kStr, kTestKey, 3), "STR base adjustment");
	const auto dex = service.read(player, kDex);
	const auto base = dex ? dex->base : 0;
	record(change, player,
		service.setValues(player, kDex, StatValue{ .base = base, .accumulated = 3, .active = 2, .xp = 42.5 }),
		"DEX values");
	record(change, player, service.setModifier(player, kCon, kTestKey, 4), "CON modifier");
	record(change, service.restorePendingPoints(2), "pending points");
	record(change, service.setR(1.5), "r");
	return change;
}

// Sets the test change while kTestChangeFile exists.
void applyTestChangeIfAsked()
{
	std::error_code missing;
	if (!std::filesystem::exists(kTestChangeFile, missing)) {
		return;
	}
	const auto change = withService([](StatsService& service) { return applyTestChange(service); });
	if (!change) {
		return;
	}
	SKSE::log::info("Test change applied, {} errors", change->errors.size());
	for (const auto& error : change->errors) {
		SKSE::log::error("Test change: {}", error);
	}
	applyAvDeltas("test change", change->deltas);
}

// The verbs of kTestCsfFile.
constexpr std::array<std::string_view, 13> kTestVerbs{ "advance", "increment", "modifier", "skillxp", "place", "npc",
	"difficulty", "critshift", "register", "claim", "points", "active", "buttons" };

// One line of kTestCsfFile; `skill` is the stat for "modifier", "register" and
// "active", a form ID for "place" and "npc", "player" for "difficulty" and
// "points", a name for "critshift" and "claim", and "box" for "buttons".
struct CsfCommand
{
	std::string verb;
	std::string skill;
	double      amount = 0.0;
	StatId      stat = kEnd;  // only for "npc"
};

// Whether the amount converts to the argument of CSF's interface: a finite
// float magnitude, or a whole count of 0 to UINT32_MAX; or to a stat modifier,
// a whole int32. A conversion of anything else would be undefined. The service
// itself checks an XP modifier, and a crit shift may be anything. min and max are in parentheses, since
// windows.h defines them as macros.
bool convertible(const CsfCommand& command)
{
	if (command.verb == "advance") {
		return std::isfinite(command.amount) && std::abs(command.amount) <= (std::numeric_limits<float>::max)();
	}
	if (command.verb == "modifier" || command.verb == "npc" || command.verb == "points" || command.verb == "active") {
		return command.amount >= (std::numeric_limits<std::int32_t>::min)() &&
		       command.amount <= (std::numeric_limits<std::int32_t>::max)() &&
		       std::trunc(command.amount) == command.amount;
	}
	if (command.verb == "skillxp" || command.verb == "critshift") {
		return true;
	}
	return command.amount >= 0.0 && command.amount <= (std::numeric_limits<std::uint32_t>::max)() &&
	       std::trunc(command.amount) == command.amount;
}

// The whole text as a number in the base, or nullopt.
template <class Number>
std::optional<Number> numberIn(std::string_view text, int base)
{
	Number     value{};
	const auto end = text.data() + text.size();
	const auto read = std::from_chars(text.data(), end, value, base);
	if (read.ec != std::errc{} || read.ptr != end) {
		return std::nullopt;
	}
	return value;
}

// The whole text as a number, also "nan", "inf" and "-inf", or nullopt.
std::optional<double> amountIn(std::string_view text)
{
	double     value = 0.0;
	const auto end = text.data() + text.size();
	const auto read = std::from_chars(text.data(), end, value);
	if (read.ec != std::errc{} || read.ptr != end) {
		return std::nullopt;
	}
	return value;
}

// The command in the line, or nullopt if it is none.
std::optional<CsfCommand> parseCommand(const std::string& line)
{
	std::istringstream words(line);
	CsfCommand         command;
	std::string        amount;
	words >> command.verb >> command.skill >> amount;
	const auto number = amountIn(amount);
	if (!number || std::ranges::find(kTestVerbs, command.verb) == kTestVerbs.end()) {
		return std::nullopt;
	}
	command.amount = *number;
	if (std::string stat; command.verb == "npc" && words >> stat) {
		command.stat = StatId{ stat };
	}
	return command;
}

std::vector<CsfCommand> readCsfCommands()
{
	std::ifstream           file(kTestCsfFile);
	std::vector<CsfCommand> commands;
	for (std::string line; std::getline(file, line);) {
		auto command = parseCommand(line);
		if (!command) {
			SKSE::log::error(
				"Test CSF command \"{}\": not \"advance <skill> <magnitude>\", "
				"\"increment <skill> <count>\", \"modifier <stat> <amount>\", \"skillxp <skill key> <m>\", "
				"\"place <NPC> <count>\", \"npc <reference> <amount> [stat]\", \"difficulty player <0 to 5>\", "
				"\"critshift <name> <amount>\", \"register <stat> <0 or 1>\", \"claim <owner> 1\", "
				"\"points player <n>\", \"active <stat> <n>\" or \"buttons box <n>\"; skipped",
				line);
			continue;
		}
		if (!convertible(*command)) {
			SKSE::log::error(
				"Test CSF command \"{}\": {} is not an amount this command takes; skipped", line,
				command->amount);
			continue;
		}
		commands.push_back(std::move(*command));
	}
	return commands;
}

// Sets the modifier of the player's stat under kTestKey.
void runModifierCommand(const CsfCommand& command)
{
	const auto change = withService([&](StatsService& service) {
		TestChange result;
		record(result, service.player(),
			service.setModifier(service.player(), StatId{ command.skill }, kTestKey,
				static_cast<std::int32_t>(command.amount)),
			"modifier");
		return result;
	});
	if (!change || !change->errors.empty()) {
		SKSE::log::error("Test command: modifier {} {} not set: {}", command.skill, command.amount,
			change ? change->errors.front() : "no stats service");
		return;
	}
	SKSE::log::info("Test command: modifier {} {} set", command.skill, command.amount);
	applyAvDeltas("test command", change->deltas);
}

// Sets the XP modifier on the skill's own XP under kTestKey.
void runSkillXpCommand(const CsfCommand& command)
{
	const auto set = withService([&](StatsService& service) {
		return service.setXpModifier(kTestKey, XpModifierKind::SkillXp, command.skill, command.amount);
	});
	if (!set.value_or(false)) {
		SKSE::log::error("Test command: skillxp {} {} not set: {}", command.skill, command.amount,
			set ? "rejected" : "no stats service");
		return;
	}
	SKSE::log::info("Test command: skillxp {} {} set", command.skill, command.amount);
}

// The form with the ID the command names, or nullptr and a log line.
template <class Form>
Form* commandForm(const CsfCommand& command)
{
	const auto  id = numberIn<RE::FormID>(command.skill, 16);
	auto* const form = id ? RE::TESForm::LookupByID<Form>(*id) : nullptr;
	if (form == nullptr) {
		SKSE::log::error("Test command: {} {}: no such form", command.verb, command.skill);
	}
	return form;
}

// Places NPCs at the player and logs their reference IDs, which the console
// commands of the check need.
void runPlaceCommand(const CsfCommand& command)
{
	auto* const base = commandForm<RE::TESNPC>(command);
	for (double placed = 0.0; base != nullptr && placed < command.amount; ++placed) {
		const auto reference = RE::PlayerCharacter::GetSingleton()->PlaceObjectAtMe(base, false);
		SKSE::log::info("Test command: placed {} \"{}\" as {:08X}", command.skill, base->GetName(),
			reference ? reference->GetFormID() : 0);
	}
}

// Gives the NPC stats, where the API (A1) will later do it, and sets the
// modifier of its END, or of the stat named, under kTestKey.
void runNpcCommand(const CsfCommand& command)
{
	const auto* const actor = commandForm<RE::Actor>(command);
	if (actor == nullptr) {
		return;
	}
	const auto* const race = actor->GetRace();
	const std::string raceId = race != nullptr ? race->GetFormEditorID() : "";
	const ActorId     id = actor->GetFormID();
	const auto        change = withService([&](StatsService& service) {
		TestChange result;
		if (!service.hasActor(id)) {
			record(result, id, service.addActor(id, raceId), "stats");
		}
		record(result, id,
			service.setModifier(id, command.stat, kTestKey, static_cast<std::int32_t>(command.amount)), "modifier");
		return result;
	});
	if (!change || !change->errors.empty()) {
		SKSE::log::error("Test command: npc {:08X} not set: {}", id, change ? change->errors.front() : "no stats service");
		return;
	}
	SKSE::log::info("Test command: npc {:08X} \"{}\" of race {} has stats, {} modifier {}", id, actor->GetName(), raceId,
		command.stat.name, command.amount);
	applyAvDeltas("test command", change->deltas);
}

void runDifficultyCommand(const CsfCommand& command)
{
	constexpr double kLegendary = 5.0;
	auto&            difficulty = RE::PlayerCharacter::GetSingleton()->GetGameStatsData().difficulty;
	const auto       before = difficulty;
	difficulty = static_cast<std::int32_t>((std::min)(command.amount, kLegendary));
	SKSE::log::info("Test command: difficulty {} -> {}", before, difficulty);
}

// Sets the crit shift under kTestKey and the name, as another module would.
void runCritShiftCommand(const CsfCommand& command)
{
	const auto key = std::format("{}:{}", kTestKey, command.skill);
	const bool done = withService([&](StatsService& service) {
		if (command.amount == 0.0) {
			service.removeCritShift(key);
			return;
		}
		(void)service.setCritShift(key,
			[amount = command.amount](const ActorStats&, CritKind, double) { return amount; });
	});
	if (!done) {
		SKSE::log::error("Test command: critshift {} {} not set: no stats service", command.skill, command.amount);
		return;
	}
	SKSE::log::info("Test command: crit shift {} {}", key,
		command.amount == 0.0 ? "removed" : std::format("returns {}", command.amount));
}

// The most buttons of a stat box page, or 0 for the plugin's own.
std::atomic<std::size_t> g_maxButtons{ 0 };

// Registers the stat, as the API (A1) will for another module.
void registerTestStat(StatsService& service, const CsfCommand& command, TestChange& change)
{
	auto deltas = service.registerStat(StatId{ command.skill },
		command.amount != 0.0 ? FreePoints::Granted : FreePoints::OptedOut);
	if (!deltas) {
		change.errors.push_back(deltas.error().message);
		return;
	}
	change.deltas = std::move(*deltas);
}

void setActivePoints(StatsService& service, const CsfCommand& command, TestChange& change)
{
	const StatId stat{ command.skill };
	const auto   reading = service.read(service.player(), stat);
	if (!reading) {
		change.errors.push_back(reading.error().message);
		return;
	}
	record(change, service.player(),
		service.setValues(service.player(), stat,
			StatValue{ .base = reading->base,
				.accumulated = reading->accumulated,
				.active = static_cast<std::int32_t>(command.amount),
				.xp = 0.0 }),
		"active points");
}

// The commands for the stat box that change the stats service.
TestChange applyBoxCommand(StatsService& service, const CsfCommand& command)
{
	TestChange change;
	if (command.verb == "register") {
		registerTestStat(service, command, change);
	} else if (command.verb == "claim") {
		service.claimPointAssignment(command.skill);
	} else if (command.verb == "points") {
		record(change, service.restorePendingPoints(static_cast<std::int32_t>(command.amount)), "pending points");
	} else {
		setActivePoints(service, command, change);
	}
	return change;
}

void runBoxCommand(const CsfCommand& command)
{
	const auto change = withService([&](StatsService& service) { return applyBoxCommand(service, command); });
	if (!change || !change->errors.empty()) {
		SKSE::log::error("Test command: {} {} {} not done: {}", command.verb, command.skill, command.amount,
			change ? change->errors.front() : "no stats service");
		return;
	}
	SKSE::log::info("Test command: {} {} {} set", command.verb, command.skill, command.amount);
	applyAvDeltas("test command", change->deltas);
}

void runCsfCommand(const CsfCommand& command)
{
	constexpr std::array<std::string_view, 4> boxVerbs{ "register", "claim", "points", "active" };
	if (std::ranges::find(boxVerbs, command.verb) != boxVerbs.end()) {
		runBoxCommand(command);
		return;
	}
	if (command.verb == "buttons") {
		g_maxButtons = static_cast<std::size_t>(command.amount);
		SKSE::log::info("Test command: buttons {} {} set", command.skill, command.amount);
		return;
	}
	if (command.verb == "critshift") {
		runCritShiftCommand(command);
		return;
	}
	if (command.verb == "place") {
		runPlaceCommand(command);
		return;
	}
	if (command.verb == "npc") {
		runNpcCommand(command);
		return;
	}
	if (command.verb == "difficulty") {
		runDifficultyCommand(command);
		return;
	}
	if (command.verb == "modifier") {
		runModifierCommand(command);
		return;
	}
	if (command.verb == "skillxp") {
		runSkillXpCommand(command);
		return;
	}
	SKSE::log::info("Test CSF command: {} {} {} through CSF's interface on thread {}", command.verb, command.skill,
		command.amount, REX::W32::GetCurrentThreadId());
	const bool called = command.verb == "advance" ?
	                        advanceCsfSkill(command.skill, static_cast<float>(command.amount)) :
	                        incrementCsfSkill(command.skill, static_cast<std::uint32_t>(command.amount));
	if (!called) {
		SKSE::log::error("Test CSF command: CSF's interface was not received; not run");
	}
}

// Runs kTestCsfFile's commands when a menu closes and the file changed since
// the last run.
class CsfCommands final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
	{
		if (event != nullptr && std::string_view{ event->menuName.c_str() } == RE::MessageBoxMenu::MENU_NAME) {
			SKSE::log::info("Test box: the message box menu {} on thread {}", event->opening ? "opened" : "closed",
				REX::W32::GetCurrentThreadId());
		}
		if (event == nullptr || event->opening || !changed()) {
			return RE::BSEventNotifyControl::kContinue;
		}
		auto commands = readCsfCommands();
		SKSE::log::info("Test: {} closed, running the {} CSF command(s) of {} in a task", event->menuName.c_str(),
			commands.size(), kTestCsfFile.string());
		// Through the task queue, as in the S7 run, whose CSF commands ran
		// on the thread that runs SKSE's tasks.
		SKSE::GetTaskInterface()->AddTask([commands = std::move(commands)] {
			for (const auto& command : commands) {
				runCsfCommand(command);
			}
		});
		return RE::BSEventNotifyControl::kContinue;
	}

private:
	// Whether the file exists and changed since the last call that said so.
	bool changed()
	{
		std::error_code missing;
		const auto      time = std::filesystem::last_write_time(kTestCsfFile, missing);
		if (missing) {
			return false;
		}
		const std::scoped_lock lock(mutex_);
		if (stamp_ == time) {
			return false;
		}
		stamp_ = time;
		return true;
	}

	std::mutex                                     mutex_;
	std::optional<std::filesystem::file_time_type> stamp_;
};

CsfCommands g_csfCommands;

// What kTestFailFile asks for.
struct Failures
{
	std::optional<std::string>         library;
	std::set<std::uint64_t>            ids;
	std::set<std::uint64_t>            sites;        // by the ID of the function
	std::map<std::string, std::string> trampolines;  // by module: none, far or a size
	// Calls by an ID, or 0 for CustomSkills.dll, and an offset.
	std::set<std::pair<std::uint64_t, std::uintptr_t>> writes;
	bool                                               skillIds = false;
	bool                                               levelUps = false;
	bool                                               menuHide = false;
};

// Adds what one line asks for; false if it is not one of the lines.
bool addFailure(Failures& failures, const std::string& line)
{
	std::istringstream words(line);
	std::string        kind;
	std::string        first;
	std::string        second;
	words >> kind >> first >> second;
	if (kind == "library" && !first.empty()) {
		failures.library = first;
		return true;
	}
	if (kind == "skill-id") {
		failures.skillIds = true;
		return true;
	}
	if (kind == "level-ups") {
		failures.levelUps = true;
		return true;
	}
	if (kind == "menu-hide") {
		failures.menuHide = true;
		return true;
	}
	if (kind == "trampoline" && (second == "none" || second == "far" || numberIn<std::size_t>(second, 10))) {
		failures.trampolines[first] = second;
		return true;
	}
	const auto id = first == "csf" ? std::optional<std::uint64_t>{ 0 } : numberIn<std::uint64_t>(first, 10);
	const auto offset = numberIn<std::uintptr_t>(second, 16);
	if (kind == "write" && id && offset) {
		failures.writes.emplace(*id, *offset);
		return true;
	}
	if (kind == "site" && id && *id != 0) {
		failures.sites.insert(*id);
		return true;
	}
	if (kind == "id" && id && *id != 0) {
		failures.ids.insert(*id);
		return true;
	}
	return false;
}

Failures readFailures()
{
	std::ifstream file(kTestFailFile);
	Failures      failures;
	for (std::string line; std::getline(file, line);) {
		if (addFailure(failures, line)) {
			SKSE::log::warn("Test: forces a failure: {}", line);
		} else {
			SKSE::log::error("Test: \"{}\" in {} is no failure to force (TestHooks.h); skipped", line,
				kTestFailFile.string());
		}
	}
	return failures;
}

const Failures& failures()
{
	static const Failures instance = readFailures();
	return instance;
}

// The addresses of the calls to fail. A call by an ID the Address Library does
// not have, or in CustomSkills.dll without that DLL, is logged and left out.
std::set<std::uintptr_t> findCallsToFail()
{
	std::set<std::uintptr_t> calls;
	const auto&              writes = failures().writes;
	if (writes.empty()) {
		return calls;
	}
	const AddressLookup ids;
	const auto          csf = reinterpret_cast<std::uintptr_t>(REX::W32::GetModuleHandleW(L"CustomSkills.dll"));
	for (const auto& [id, offset] : writes) {
		const auto begin = id != 0 ? ids.find(REL::ID{ id }).value_or(0) : csf;
		if (begin == 0) {
			SKSE::log::error("Test: no write to fail at {} + {:#x}: {}", id != 0 ? std::to_string(id) : "csf", offset,
				id != 0 ? "the Address Library has no such ID" : "CustomSkills.dll is not loaded");
			continue;
		}
		calls.insert(begin + offset);
	}
	return calls;
}

// "00012FD0 \"Firebolt\"", or "none".
std::string formText(const RE::TESForm* form)
{
	return form != nullptr ? std::format("{:08X} \"{}\"", form->GetFormID(), form->GetName()) : "none";
}

// The game's crit roll, hooked only to log it with the chance (CritChance.cpp).
constexpr REL::ID kHitCrit{ 44016 };
// The game's random number: (generator, maximum).
constexpr REL::ID     kRandom{ 68276 };
constexpr std::size_t kHitCritScanLength = 0x4F9;
// mov edx, 0xFFFFFFFF (maximum); mov rcx, rax (generator): right before the
// roll.
constexpr std::array<std::uint8_t, 8> kRollCallPrefix{ 0xBA, 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 0x8B, 0xC8 };

using Random = std::uint32_t (*)(void*, std::uint32_t);
// The target of the replaced call. Set before the call is patched.
Random            g_random = nullptr;
std::atomic<bool> g_critRollHooked{ false };

// A chance waiting for the game's roll, which follows it on the same thread.
struct PendingCrit
{
	std::string  text;
	std::int32_t threshold = 0;
};
thread_local std::optional<PendingCrit> t_weaponCrit;

// The game rolls in steps of 0.1 %: modulo 1000, against the chance times 10.
constexpr std::uint32_t kRollRange = 1000;

std::int32_t rollThreshold(float chance)
{
	constexpr float kStepsPerPercent = 10.0F;
	constexpr float kSure = 100.0F;
	return static_cast<std::int32_t>((std::min)(chance, kSure) * kStepsPerPercent);
}

std::uint32_t critRoll(void* generator, std::uint32_t maximum)
{
	const auto value = g_random(generator, maximum);
	if (const auto crit = std::exchange(t_weaponCrit, std::nullopt)) {
		const auto roll = static_cast<std::int32_t>(value % kRollRange);
		SKSE::log::info("Test crit: {}; roll {} of {} against {}: {}", crit->text, roll, kRollRange, crit->threshold,
			roll < crit->threshold ? "crit" : "no crit");
	}
	return value;
}

std::string termsText(const CritTerms& terms)
{
	return std::format("bonus {}, penalty {}, cap {}", terms.bonus, terms.penalty, terms.cap);
}

std::string_view itemTypeText(RE::MagicSystem::SpellType type)
{
	using Type = RE::MagicSystem::SpellType;
	switch (type) {
	case Type::kSpell:
		return "spell";
	case Type::kAbility:
		return "ability";
	case Type::kPoison:
		return "poison";
	case Type::kEnchantment:
		return "weapon or armor enchantment";
	case Type::kVoicePower:
		return "shout";
	case Type::kStaffEnchantment:
		return "staff enchantment";
	case Type::kScroll:
		return "scroll";
	default:
		return "other";
	}
}

std::string_view sourceText(RE::MagicSystem::CastingSource source)
{
	using Source = RE::MagicSystem::CastingSource;
	switch (source) {
	case Source::kLeftHand:
		return "left hand";
	case Source::kRightHand:
		return "right hand";
	case Source::kOther:
		return "other";
	case Source::kInstant:
		return "instant";
	default:
		return "none";
	}
}

std::string outcomeText(const RE::ActiveEffect& effect, const SpellCrit& crit)
{
	switch (crit.outcome) {
	case SpellOutcome::NoHealthDamage:
		return "skipped, no Health damage";
	case SpellOutcome::OwnHealth:
		return "skipped, the caster's own Health";
	case SpellOutcome::NotFromHand:
		return "skipped, not cast from a hand by a spell or a staff";
	case SpellOutcome::NoStats:
		return "skipped, the caster has no stats";
	case SpellOutcome::Rolled:
		break;
	}
	return std::format("{} -> {} %; roll {} of 100: {}, magnitude {} -> {}", termsText(crit.terms), crit.chance, crit.roll,
		crit.roll < crit.chance ? std::format("crit x{}", crit.multiplier) : "no crit", crit.before, effect.magnitude);
}

// One stay under water of an actor.
struct Dive
{
	using Clock = std::chrono::steady_clock;

	Clock::time_point     lastLine;
	double                gameSeconds = 0.0;  // the time the game counted
	std::optional<double> factor;
	bool                  usedUp = false;
};

// The dives by actor. The updates of the actors run on several threads.
class Dives
{
public:
	// The line to log for the update, if any.
	std::optional<std::string> add(RE::FormID actor, const BreathUpdate& update)
	{
		const std::scoped_lock lock(mutex_);
		const auto             found = dives_.find(actor);
		if (update.game > update.before || (update.game == update.before && update.before > 0.0F)) {
			return found != dives_.end() ? std::optional{ end(found) } : std::nullopt;
		}
		if (found == dives_.end()) {
			// An actor without breath that is not followed yet, as after a load.
			return update.game < update.before ? std::optional{ begin(actor, update) } : std::nullopt;
		}
		return next(found->second, update);
	}

	void clear()
	{
		const std::scoped_lock lock(mutex_);
		dives_.clear();
	}

private:
	using Map = std::map<RE::FormID, Dive>;

	std::string                       begin(RE::FormID actor, const BreathUpdate& update);
	std::string                       end(Map::iterator dive);
	static std::optional<std::string> next(Dive& dive, const BreathUpdate& update);

	std::mutex mutex_;
	Map        dives_;
};

std::string factorText(const std::optional<double>& factor)
{
	return factor ? std::format("factor x{}", *factor) : "no stats";
}

std::string Dives::begin(RE::FormID actor, const BreathUpdate& update)
{
	dives_[actor] = Dive{ .lastLine = Dive::Clock::now(),
		.gameSeconds = double{ update.before } - update.game,
		.factor = update.factor };
	return std::format("begins, {:.2f} s left, {}", update.before, factorText(update.factor));
}

std::string Dives::end(Map::iterator dive)
{
	const auto text = std::format("refilled after {:.2f} s", dive->second.gameSeconds);
	dives_.erase(dive);
	return text;
}

std::optional<std::string> Dives::next(Dive& dive, const BreathUpdate& update)
{
	constexpr std::chrono::seconds kLinePause{ 5 };
	dive.gameSeconds += double{ update.before } - update.game;
	// The game drowns the actor from the update on that leaves it no breath.
	if (update.game <= 0.0F) {
		if (std::exchange(dive.usedUp, true)) {
			return std::nullopt;
		}
		return std::format("used up after {:.2f} s, {}", dive.gameSeconds, factorText(dive.factor));
	}
	const auto now = Dive::Clock::now();
	const bool changed = update.factor != dive.factor;
	if (!changed && now - dive.lastLine < kLinePause) {
		return std::nullopt;
	}
	dive.lastLine = now;
	dive.factor = update.factor;
	return std::format("{} after {:.2f} s, {:.2f} s left, {}", changed ? "changes" : "holds", dive.gameSeconds,
		update.written, factorText(update.factor));
}

Dives g_dives;

std::string keyed(const std::map<std::string, std::int32_t>& amounts)
{
	std::string text;
	for (const auto& [key, amount] : amounts) {
		text += std::format("{}{} {:+}", text.empty() ? "" : ", ", key, amount);
	}
	return text;
}

// "900x479", the panel of the stat menu's movie.
std::string panelText(const RE::GFxMovieView& movie)
{
	return std::format("{}x{}", movie.GetVariableDouble("_root.panelSize.width"),
		movie.GetVariableDouble("_root.panelSize.height"));
}

// The lines of the page, then what its rows show next to their buttons.
std::string menuTexts(const Page& page)
{
	std::string text;
	const auto  add = [&](const TextLine& line) {
		text += std::format("{}{}{}", text.empty() ? "" : " | ", line.name, line.rest);
	};
	std::ranges::for_each(page.lines, add);
	for (const auto& button : page.buttons) {
		if (button.row) {
			add(button.row->detail);
		}
	}
	return text;
}

std::string_view changeText(PageChange change)
{
	switch (change) {
	case PageChange::Opened:
		return "opened";
	case PageChange::Turned:
		return "turned";
	case PageChange::PointSpent:
		return "point spent";
	case PageChange::Unchanged:
		return "unchanged";
	}
	return "?";
}

// One line per stat, then the contributions.
std::vector<std::string> describePlayer(const StatsService& service)
{
	const auto snapshot = service.actorSnapshot(service.player());
	if (!snapshot) {
		return { std::format("no player: {}", snapshot.error().message) };
	}
	const ActorStats&        stats = snapshot->stats;
	std::vector<std::string> lines{ std::format("player {:08X}, race {}, multiplier {}, r {}, N {}, pending points {}",
		service.player(), snapshot->race, stats.multiplier, service.r(), service.n(), service.pendingPoints()) };
	for (const auto& [id, value] : stats.values) {
		const auto adjustments = stats.baseAdjustments.find(id);
		const auto modifiers = stats.modifiers.find(id);
		const auto defaultBase = stats.defaultBases.find(id);
		lines.push_back(std::format("{} base {} [{}], default base {}, accumulated {}, active {}, xp {}, modifiers [{}]",
			id.name, value.base, adjustments != stats.baseAdjustments.end() ? keyed(adjustments->second) : "",
			defaultBase != stats.defaultBases.end() ? std::to_string(defaultBase->second) : "none", value.accumulated,
			value.active, value.xp, modifiers != stats.modifiers.end() ? keyed(modifiers->second) : ""));
	}
	std::string contributions;
	for (const auto& [actorValue, amount] : snapshot->ledger.contributions) {
		contributions += std::format("{}{} {}", contributions.empty() ? "" : ", ", actorValue, amount);
	}
	lines.push_back(std::format("contributions [{}]", contributions));
	return lines;
}
}

void testLogBuild()
{
	SKSE::log::warn("Test build: the hooks of the in-game checks are on (TOM_STATS_TEST_HOOKS); not for a release");
	(void)failures();
}

void testLogPlayer(std::string_view when)
{
	const auto lines = withService([](const StatsService& service) { return describePlayer(service); });
	if (!lines) {
		SKSE::log::info("Test {}: no stats service", when);
		return;
	}
	for (const auto& line : *lines) {
		SKSE::log::info("Test {}: {}", when, line);
	}
}

void testLogActorValues(std::string_view when, RE::Actor& actor)
{
	constexpr std::array pools{ RE::ActorValue::kHealth, RE::ActorValue::kMagicka, RE::ActorValue::kStamina };
	const auto*          owner = actor.AsActorValueOwner();
	for (const auto pool : pools) {
		SKSE::log::info("Test {}: actor {:08X} {} {} (base {}, permanent {}, temporary {}, damage {})", when,
			actor.GetFormID(), pool, owner->GetActorValue(pool), owner->GetBaseActorValue(pool),
			actor.GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, pool),
			actor.GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, pool),
			actor.GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, pool));
	}
}

void testLogSkillXpUse(const SkillXpAward& award, const std::optional<SkillUseFactor>& factor, float added)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!factor) {
		SKSE::log::info("Test skill XP ({}): {}, a use, on thread {}: {} XP, {} after the perks, no factor, {} added",
			pathText(award.path), award.skill, thread, award.before, award.after, added);
		return;
	}
	SKSE::log::info(
		"Test skill XP ({}): {}, a use, on thread {}: {} XP, {} after the perks, factor x{} (learning bonus {}, "
		"modifiers x{}), {} added",
		pathText(award.path), award.skill, thread, award.before, award.after, factor->value(), factor->learningBonus,
		factor->modifiers, added);
}

void testLogSkillXpGrant(const SkillXpAward& award)
{
	SKSE::log::info("Test skill XP ({}): {}, a whole level, on thread {}: {} XP, {} after the perks, no factor",
		pathText(award.path), award.skill, REX::W32::GetCurrentThreadId(), award.before, award.after);
}

void testLogHit(const RE::HitData& hit)
{
	const auto  projectile = hit.sourceRef.get();
	const auto* weapon = hit.weapon;
	SKSE::log::info("Test damage: a hit, weapon {}, projectile {}, flags {:#x}, {} damage before the difficulty",
		formText(weapon), formText(projectile ? projectile->GetBaseObject() : nullptr), hit.flags.underlying(),
		hit.totalDamage);
}

void testLogEffect(const RE::ActiveEffect& effect, bool poison)
{
	SKSE::log::info("Test damage: a magic effect, {} of {}{}", formText(effect.GetBaseObject()), formText(effect.spell),
		poison ? ", a poison" : "");
}

void testLogDamage(RE::Actor& actor, const RE::Actor* source, const RedirectedDamage& damage)
{
	std::string split = "not redirected";
	if (damage.share) {
		split = std::format("share {}, {} of {} from the pool", *damage.share, damage.fromPool, damage.available);
	} else if (damage.kind) {
		split = "no stats";
	}
	const auto* values = actor.AsActorValueOwner();
	SKSE::log::info(
		"Test damage: {}, {} -> {}, on thread {}: {} damage, {}, {} to Health; left: Health {}, Stamina {}, Magicka {}",
		damage.kind ? damageKindText(*damage.kind) : "no kind", formText(source), formText(&actor),
		REX::W32::GetCurrentThreadId(), damage.damage, split, damage.toHealth,
		values->GetActorValue(RE::ActorValue::kHealth), values->GetActorValue(RE::ActorValue::kStamina),
		values->GetActorValue(RE::ActorValue::kMagicka));
}

void testLogWeaponCrit(const RE::Actor& attacker, const RE::Actor* target, const RE::TESObjectWEAP* weapon,
	const WeaponCrit& crit)
{
	const auto terms = crit.terms ? std::format("{}, weapon x{}", termsText(*crit.terms), crit.scale) : "no stats";
	auto       text = std::format("weapon, {} -> {}, weapon {}, on thread {}: game {} %, {} -> {} %", formText(&attacker),
		formText(target), formText(weapon), REX::W32::GetCurrentThreadId(), crit.game, terms, crit.total);
	if (!g_critRollHooked) {
		SKSE::log::info("Test crit: {}; roll not seen", text);
		return;
	}
	t_weaponCrit = PendingCrit{ .text = std::move(text), .threshold = rollThreshold(crit.total) };
}

void testLogSpellCrit(const RE::ActiveEffect& effect, const RE::Actor& caster, const RE::TESObjectREFR* target,
	const SpellCrit& crit)
{
	const auto type = effect.spell != nullptr ? itemTypeText(effect.spell->GetSpellType()) : "no item";
	SKSE::log::info("Test crit: effect, {} -> {}, {} of {}, {}, source {}, on thread {}: {}", formText(&caster),
		formText(target), formText(effect.GetBaseObject()), formText(effect.spell), type, sourceText(effect.castingSource),
		REX::W32::GetCurrentThreadId(), outcomeText(effect, crit));
}

void testLogBreath(const RE::Actor& actor, const BreathUpdate& update)
{
	if (const auto line = g_dives.add(actor.GetFormID(), update)) {
		SKSE::log::info("Test breath: {}, on thread {}: {}", formText(&actor), REX::W32::GetCurrentThreadId(), *line);
	}
}

void testLogFall(RE::Actor& actor, const MitigatedFall& fall)
{
	const auto mitigation = fall.mitigation ? std::format("mitigation {}, x{}", *fall.mitigation, fall.factor) : "no stats";
	SKSE::log::info("Test fall: {}, on thread {}: {} from the formula, {} after the perks, {} -> {} damage; Health {}",
		formText(&actor), REX::W32::GetCurrentThreadId(), fall.formula, fall.perks, mitigation, fall.damage,
		actor.AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth));
}

void testLogBox(const MessageBox& box, const RE::MessageBoxData& data)
{
	std::string text = box.text;
	for (auto at = text.find('\n'); at != std::string::npos; at = text.find('\n', at)) {
		text.replace(at, 1, " | ");
	}
	std::string buttons;
	for (std::size_t i = 0; i < box.buttons.size(); ++i) {
		buttons += std::format("{}{} \"{}\"", i == 0 ? "" : ", ", i, box.buttons[i]);
	}
	SKSE::log::info("Test box: {}, {} lines: {}", box.name, std::ranges::count(box.text, '\n') + 1, text);
	SKSE::log::info("Test box: {}, {} buttons: {}; isCancellable {}, cancelButtonIndex {}, on thread {}", box.name,
		box.buttons.size(), buttons, data.isCancellable, data.cancelButtonIndex, REX::W32::GetCurrentThreadId());
}

void testLogBoxAnswer(std::string_view name, std::size_t button)
{
	SKSE::log::info("Test box: {}, the callback runs with button {} on thread {}", name, button,
		REX::W32::GetCurrentThreadId());
}

void testLogBoxUnanswered(std::string_view name)
{
	SKSE::log::info("Test box: {}, gone without a callback on thread {}", name, REX::W32::GetCurrentThreadId());
}

void testLogKey(const RE::ButtonEvent& button, std::uint32_t keyCode, const KeyContext& context)
{
	if (!context.skillsMenuOpen && !context.messageBoxWaiting) {
		return;
	}
	SKSE::log::info("Test key: {} down, user event '{}'; skills menu {}, typing {}, message box waiting {}", keyCode,
		button.GetUserEvent().c_str(), context.skillsMenuOpen ? "open" : "closed", context.typing,
		context.messageBoxWaiting);
}

void testLogMenuMouse(const RE::MenuCursor& cursor, const RE::GFxMovieView& movie)
{
	const auto&   position = cursor.GetRuntimeData();
	RE::GViewport viewport;
	movie.GetViewport(&viewport);
	SKSE::log::info("Test menu: the cursor is at {} {}, its screen {}x{}; the movie's viewport is {}x{} at {} {}, its mouse at {} {}",
		position.cursorPosX, position.cursorPosY, position.screenWidthX, position.screenWidthY, viewport.width,
		viewport.height, viewport.left, viewport.top, movie.GetVariableDouble("_root._xmouse"),
		movie.GetVariableDouble("_root._ymouse"));
}

void testLogMenuFit(const MenuView& view, std::size_t arguments, const RE::GFxMovieView& movie)
{
	SKSE::log::info("Test menu: FitPages with {} pages, {} arguments: panel {}", view.all.size(), arguments,
		panelText(movie));
}

void testLogMenuPage(const MenuView& view, const RE::GFxMovieView& movie)
{
	const Page& page = view.page;
	std::string buttons;
	for (std::size_t i = 0; i < page.buttons.size(); ++i) {
		const auto& button = page.buttons[i];
		buttons += std::format("{}{} \"{}\"", i == 0 ? "" : ", ", i, button.row ? button.row->button : button.text);
	}
	SKSE::log::info("Test menu: {} \"{}\" ({}), {} lines, buttons {}; highlight on {}, panel {}, on thread {}",
		page.layout == PageLayout::List ? "list" : "overview", page.heading, changeText(view.change), page.lines.size(),
		buttons, movie.GetVariableDouble("_root.focused"), panelText(movie), REX::W32::GetCurrentThreadId());
	SKSE::log::info("Test menu: its texts: {}", menuTexts(page));
}

void testLogMenuAnswer(std::size_t button, std::chrono::milliseconds shownFor, const RE::GFxMovieView& movie)
{
	SKSE::log::info("Test menu: button {} counts, {} ms after the page appeared, mouse at {} {}", button,
		shownFor.count(), movie.GetVariableDouble("_root._xmouse"), movie.GetVariableDouble("_root._ymouse"));
}

std::size_t testMaxButtons(std::size_t asked)
{
	const std::size_t set = g_maxButtons;
	return set != 0 ? set : asked;
}

void testHookCritRoll(const AddressLookup& ids)
{
	const auto function = ids.find(kHitCrit);
	const auto target = ids.find(kRandom);
	const auto call = function && target ? findCallAfter(codeAt(*function, kHitCritScanLength), *function, kRollCallPrefix, *target) :
	                                       std::unexpected("the Address Library lacks its IDs");
	auto&      trampoline = SKSE::GetTrampoline();
	if (!call || !checkTrampoline(trampoline, kNearCallJumpSize, std::array{ *function + call->offset + kNearCallLength })) {
		SKSE::log::error("Test: the crit roll is not hooked: {}", call ? "no room in the trampoline" : call.error());
		return;
	}
	g_random = reinterpret_cast<Random>(*target);
	g_critRollHooked = writeNearCall(trampoline, *function + call->offset, reinterpret_cast<std::uintptr_t>(&critRoll));
	SKSE::log::info("Test: the crit roll at {} + {:#x} is {}hooked", kHitCrit.id(), call->offset,
		g_critRollHooked ? "" : "not ");
}

std::size_t testTrampolineSize()
{
	return kNearCallJumpSize;
}

void testAfterLoad()
{
	g_dives.clear();
	applyTestChangeIfAsked();
	testLogPlayer("after the load");
}

std::uint32_t testStatsRecordVersion()
{
	std::error_code missing;
	if (!std::filesystem::exists(kTestNewerFile, missing)) {
		return kStatsRecordVersion;
	}
	SKSE::log::warn("Test: the STAT record gets version {}, as from a newer build", kStatsRecordVersion + 1);
	return kStatsRecordVersion + 1;
}

void testRegisterCsfCommands()
{
	RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(&g_csfCommands);
	SKSE::log::info("Test: closing a menu runs the CSF commands of {} once it changed", kTestCsfFile.string());
}

std::filesystem::path testAddressLibrary(const std::filesystem::path& real)
{
	const auto& library = failures().library;
	return library ? std::filesystem::path{ *library } : real;
}

bool testMissesId(std::uint64_t id)
{
	return failures().ids.contains(id);
}

std::optional<TrampolineMemory> testTrampolineMemory(std::string_view module, const TrampolineMemory& asked)
{
	const auto forced = failures().trampolines.find(std::string{ module });
	if (forced == failures().trampolines.end()) {
		return asked;
	}
	if (forced->second == "none") {
		return std::nullopt;
	}
	if (forced->second == "far") {
		// 64 GB below, or above for a module that lies lower.
		constexpr std::uintptr_t kFar = std::uintptr_t{ 1 } << 36;
		return TrampolineMemory{ .moduleEnd = asked.moduleEnd > 2 * kFar ? asked.moduleEnd - kFar : asked.moduleEnd + kFar,
			.size = asked.size };
	}
	return TrampolineMemory{ .moduleEnd = asked.moduleEnd,
		.size = numberIn<std::size_t>(forced->second, 10).value_or(asked.size) };
}

bool testFailsWrite(std::uintptr_t call)
{
	// Found at the first write, at kDataLoaded, when every plugin is loaded.
	static const std::set<std::uintptr_t> calls = findCallsToFail();
	return calls.contains(call);
}

bool testHidesSite(std::uint64_t function)
{
	return failures().sites.contains(function);
}

bool testHidesSkillIds()
{
	return failures().skillIds;
}

bool testHoldsLevelUps()
{
	return failures().levelUps;
}

bool testLosesMenuHide()
{
	static std::atomic<bool> lost{ false };
	if (!failures().menuHide || lost.exchange(true)) {
		return false;
	}
	SKSE::log::warn("Test: the request to close the stat menu is lost");
	return true;
}
}
