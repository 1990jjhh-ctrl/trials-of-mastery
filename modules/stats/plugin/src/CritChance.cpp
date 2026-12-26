#include "CritChance.h"

#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/effects.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE). How they were found: docs/stats/PLAN.md, S5.
//
// The crit part of computing a hit, which every hit of a weapon goes through.
constexpr REL::ID kHitCrit{ 44016 };
// BGSEntryPoint::HandleEntryPoint(entry point, perk owner, ...).
constexpr REL::ID kHandleEntryPoint{ 23526 };

// The length of kHitCrit on 1.7.104.
constexpr std::size_t kHitCritScanLength = 0x4F9;
// mov rdx, rbx (target); mov ecx, 0x11 (Mod Enemy Critical Hit Chance): right
// before the last perk entry call that changes the chance.
constexpr std::array<std::uint8_t, 8> kLastPerkCallPrefix{ 0x48, 0x8B, 0xD3, 0xB9, 0x11, 0x00, 0x00, 0x00 };

using HandleEntryPoint = void (*)(std::uint32_t, RE::Actor*, RE::TESObjectWEAP*, RE::Actor*, float*);
// The target of the replaced call. Set before the call is patched.
HandleEntryPoint g_handleEntryPoint = nullptr;

std::string_view kindText(CritKind kind)
{
	return kind == CritKind::Physical ? "physical" : "magic";
}

std::size_t indexOf(CritKind kind)
{
	return static_cast<std::size_t>(std::to_underlying(kind));
}

// What the service says about one actor's crits of one kind.
struct ActorCrit
{
	CritParts parts;
	double    cap = 0.0;
};

// Whether this is the first call for the kind and the owner in this session.
bool isFirstReport(CritKind kind, const std::string& owner)
{
	static std::mutex                                 mutex;
	static std::set<std::pair<CritKind, std::string>> reported;
	const std::scoped_lock                            lock(mutex);
	return reported.emplace(kind, owner).second;
}

// Logs the terms that count as 0, each once per session and kind: another
// module's shift can return one at every hit.
void logIgnoredTerms(const CritParts& parts, CritKind kind, RE::FormID actor)
{
	for (const auto& term : parts.ignored) {
		if (!isFirstReport(kind, term.owner)) {
			continue;
		}
		SKSE::log::warn("Crit chance: {} is {} for the {} attacks of actor {:08X}; it counts as 0 (logged once)",
			term.owner.empty() ? "the base crit chance" : std::format("the shift of {}", term.owner), term.value,
			kindText(kind), actor);
	}
}

// Logs the thread of the first attack of each kind on this thread.
void logThreadOnce(CritKind kind)
{
	thread_local std::array<bool, 2> logged{};
	if (std::exchange(logged[indexOf(kind)], true)) {
		return;
	}
	SKSE::log::info("Crit chance: first {} attack of an actor with stats on thread {}", kindText(kind),
		REX::W32::GetCurrentThreadId());
}

// The actor's crits of the kind, or nullopt without a service or stats of the
// actor, as for most NPCs.
std::optional<ActorCrit> critOf(RE::FormID actor, CritKind kind)
{
	const auto crit = withService([&](const StatsService& service) -> std::optional<ActorCrit> {
		// Asked first, since a failed read builds its error's text.
		if (!service.hasActor(actor)) {
			return std::nullopt;
		}
		return ActorCrit{ .parts = service.critParts(actor, kind).value_or(CritParts{}), .cap = service.critChanceCap() };
	}).value_or(std::nullopt);
	if (crit) {
		logIgnoredTerms(crit->parts, kind, actor);
		logThreadOnce(kind);
	}
	return crit;
}

// Logs the first failure of each kind.
void logFailureOnce(CritKind kind, std::string_view reason)
{
	static std::array<std::atomic<bool>, 2> logged{};
	if (!logged[indexOf(kind)].exchange(true)) {
		SKSE::log::error("Crit chance: a {} attack failed: {}; it stays as the game made it (logged once)",
			kindText(kind), reason);
	}
}

// Runs the part of a hook that is not the game's. Nothing may escape into the
// game, which would end it; the shifts are other modules' code, so that may be
// anything.
template <class Function>
void guarded(CritKind kind, Function&& function)
{
	try {
		std::forward<Function>(function)();
	} catch (const std::exception& error) {
		logFailureOnce(kind, error.what());
	} catch (...) {
		logFailureOnce(kind, "an exception of an unknown type");
	}
}

// Applies the attacker's crits to the chance the game computed, in percent.
void addPhysicalCrit(const RE::Actor& attacker, const RE::TESObjectWEAP* weapon, float& chance)
{
	const auto crit = critOf(attacker.GetFormID(), CritKind::Physical);
	if (!crit) {
		return;
	}
	const double scale = weapon != nullptr ? weaponCritScale(weapon->criticalData.prcntMult) : 1.0;
	chance = static_cast<float>(totalCritChance(chance, crit->parts, scale, crit->cap));
}

// Replaces the call of the target's Mod Enemy Critical Hit Chance.
void lastPerkCall(std::uint32_t entryPoint, RE::Actor* target, RE::TESObjectWEAP* weapon, RE::Actor* attacker,
	float* chance)
{
	g_handleEntryPoint(entryPoint, target, weapon, attacker, chance);
	if (attacker != nullptr) {
		guarded(CritKind::Physical, [&] { addPhysicalCrit(*attacker, weapon, *chance); });
	}
}

// Replaces the call and returns its offset in kHitCrit.
std::expected<std::size_t, std::string> hookHitCrit(const AddressLookup& ids)
{
	if (const auto known = ids.require(std::array{ kHitCrit, kHandleEntryPoint }); !known) {
		return std::unexpected(known.error());
	}
	const auto function = ids.find(kHitCrit).value_or(0);
	const auto target = ids.find(kHandleEntryPoint).value_or(0);
	const auto code = testHidesSite(kHitCrit.id()) ? std::span<const std::uint8_t>{} : codeAt(function, kHitCritScanLength);
	const auto found = findCallAfter(code, function, kLastPerkCallPrefix, target);
	if (!found) {
		return std::unexpected(
			std::format("the last perk entry call for the chance ({}) was not found: {}", kHitCrit.id(), found.error()));
	}
	const auto call = function + found->offset;
	auto&      trampoline = SKSE::GetTrampoline();
	if (const auto room = checkTrampoline(trampoline, kCritChanceTrampolineSize, std::array{ call + kNearCallLength });
		!room) {
		return std::unexpected(room.error());
	}
	g_handleEntryPoint = reinterpret_cast<HandleEntryPoint>(target);
	if (!writeNearCall(trampoline, call, reinterpret_cast<std::uintptr_t>(&lastPerkCall))) {
		return std::unexpected(
			std::format("the last perk entry call for the chance ({}) could not be written", kHitCrit.id()));
	}
	return found->offset;
}

// Whether there is a stats service; without one, logs that `what` is off.
bool hasService(std::string_view what)
{
	if (withService([](const StatsService& /*service*/) {})) {
		return true;
	}
	SKSE::log::warn("Crit chance: no stats service on thread {}, so nothing is hooked; {} this session",
		REX::W32::GetCurrentThreadId(), what);
	return false;
}

constexpr std::string_view kPhysicalOff = "weapons keep the game's crit chance";
}

void installPhysicalCrits(const AddressLookup& ids)
{
	if (!hasService(kPhysicalOff)) {
		return;
	}
	const auto offset = hookHitCrit(ids);
	if (!offset) {
		SKSE::log::error("Crit chance: {}; {} this session", offset.error(), kPhysicalOff);
		return;
	}
	SKSE::log::info("Crit chance: hooked the last perk entry call for the chance at {} + {:#x}; installed on thread {}",
		kHitCrit.id(), *offset, REX::W32::GetCurrentThreadId());
}
}
