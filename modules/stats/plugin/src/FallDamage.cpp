#include "FallDamage.h"

#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/effects.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE). How they were found: docs/stats/PLAN.md, S10.
//
// float(actor, distance, factor on the free height): the damage of a fall,
// which a landing and a ragdoll that gets up both ask for.
constexpr REL::ID kFallDamage{ 38273 };
// BGSEntryPoint::HandleEntryPoint(entry point, perk owner, ...).
constexpr REL::ID kHandleEntryPoint{ 23526 };

// The length of kFallDamage on 1.7.104.
constexpr std::size_t kFallDamageScanLength = 0xD0;
// mov rdx, rbx (actor); mov ecx, 0x3A (Mod Falling Damage): right before the
// only perk entry call of kFallDamage.
constexpr std::array<std::uint8_t, 8> kPerkCallPrefix{ 0x48, 0x8B, 0xD3, 0xB9, 0x3A, 0x00, 0x00, 0x00 };

using HandleEntryPoint = void (*)(std::uint32_t, RE::Actor*, float*);
// The target of the replaced call. Set before the call is patched.
HandleEntryPoint g_handleEntryPoint = nullptr;

// Logs the thread of the first fall on this thread.
void logThreadOnce()
{
	thread_local bool logged = false;
	if (!std::exchange(logged, true)) {
		SKSE::log::info("Fall damage: first fall of an actor with stats on thread {}", REX::W32::GetCurrentThreadId());
	}
}

// Logs the first mitigation that is not finite, which a patched curve can give.
void logNotFiniteOnce(RE::FormID actor, double mitigation)
{
	static std::atomic<bool> logged{ false };
	if (!std::isfinite(mitigation) && !logged.exchange(true)) {
		SKSE::log::warn("Fall damage: the mitigation of actor {:08X} is {}; it counts as 0 (logged once)", actor,
			mitigation);
	}
}

// The actor's mitigation, or nullopt without a service or stats of the actor,
// as for most NPCs.
std::optional<double> mitigationOf(RE::FormID actor)
{
	return withService([&](const StatsService& service) -> std::optional<double> {
		// Asked first, since a failed read builds its error's text.
		if (!service.hasActor(actor)) {
			return std::nullopt;
		}
		return service.fallDamageMitigation(actor).value_or(0.0);
	}).value_or(std::nullopt);
}

// The damage times the factor, or as it is if a float cannot hold that.
float scaled(float damage, double factor)
{
	const double product = damage * factor;
	return std::abs(product) <= (std::numeric_limits<float>::max)() ? static_cast<float>(product) : damage;
}

MitigatedFall mitigate(RE::FormID actor, float formula, float perks)
{
	const auto mitigation = mitigationOf(actor);
	if (!mitigation) {
		return { .mitigation = std::nullopt, .formula = formula, .perks = perks, .damage = perks };
	}
	logThreadOnce();
	logNotFiniteOnce(actor, *mitigation);
	const double factor = fallDamageFactor(*mitigation);
	return { .mitigation = mitigation,
		.factor = factor,
		.formula = formula,
		.perks = perks,
		.damage = scaled(perks, factor) };
}

// Replaces the perk entry call. Nothing may escape into the game, which would
// end it; what fails here leaves the damage as the perks made it.
void perkCall(std::uint32_t entryPoint, RE::Actor* actor, float* damage)
{
	const float formula = *damage;
	g_handleEntryPoint(entryPoint, actor, damage);
	try {
		const auto fall = mitigate(actor->GetFormID(), formula, *damage);
		*damage = fall.damage;
		testLogFall(*actor, fall);
	} catch (const std::exception& error) {
		static std::atomic<bool> logged{ false };
		if (!logged.exchange(true)) {
			SKSE::log::error("Fall damage: a fall failed: {}; its damage is not mitigated (logged once)", error.what());
		}
	}
}

// Replaces the call and returns its offset in kFallDamage.
std::expected<std::size_t, std::string> hookPerkCall(const AddressLookup& ids)
{
	if (const auto known = ids.require(std::array{ kFallDamage, kHandleEntryPoint }); !known) {
		return std::unexpected(known.error());
	}
	const auto function = ids.find(kFallDamage).value_or(0);
	const auto target = ids.find(kHandleEntryPoint).value_or(0);
	const auto code = testHidesSite(kFallDamage.id()) ? std::span<const std::uint8_t>{} : codeAt(function, kFallDamageScanLength);
	const auto found = findCallAfter(code, function, kPerkCallPrefix, target);
	if (!found) {
		return std::unexpected(
			std::format("the perk entry call for the damage ({}) was not found: {}", kFallDamage.id(), found.error()));
	}
	const auto call = function + found->offset;
	auto&      trampoline = SKSE::GetTrampoline();
	if (const auto room = checkTrampoline(trampoline, kFallDamageTrampolineSize, std::array{ call + kNearCallLength });
		!room) {
		return std::unexpected(room.error());
	}
	g_handleEntryPoint = reinterpret_cast<HandleEntryPoint>(target);
	if (!writeNearCall(trampoline, call, reinterpret_cast<std::uintptr_t>(&perkCall))) {
		return std::unexpected(
			std::format("the perk entry call for the damage ({}) could not be written", kFallDamage.id()));
	}
	return found->offset;
}
}

void installFallDamage(const AddressLookup& ids)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn(
			"Fall damage: no stats service on thread {}, so nothing is hooked; falls keep the game's damage this session",
			thread);
		return;
	}
	const auto offset = hookPerkCall(ids);
	if (!offset) {
		SKSE::log::error("Fall damage: {}; falls keep the game's damage this session", offset.error());
		return;
	}
	SKSE::log::info("Fall damage: hooked the perk entry call for the damage at {} + {:#x}; installed on thread {}",
		kFallDamage.id(), *offset, thread);
}
}
