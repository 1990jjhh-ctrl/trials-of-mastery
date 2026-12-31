#include "BreathDuration.h"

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
// Actor::Update, which counts the breath down and lets the player drown.
constexpr REL::ID kActorUpdate{ 37348 };
// void SetBreath(process, seconds): writes HighProcessData::breathTimer.
constexpr REL::ID kSetBreath{ 39351 };

// The length of kActorUpdate on 1.7.104.
constexpr std::size_t kActorUpdateScanLength = 0x12C0;

// movaps xmm1, xmm9 (seconds); mov rcx, [r14 + 0xF8] (process): right before
// the call of kSetBreath. 0xF8 is where Actor::currentProcess is from 1.6.629
// on, so the process comes from the actor in r14. Older builds have it at 0xF0
// and do not match.
constexpr std::array<std::uint8_t, 11> kActorProcessPrefix{ 0x41, 0x0F, 0x28, 0xC9, 0x49, 0x8B, 0x8E, 0xF8, 0x00, 0x00,
	0x00 };

// mov r9, r14: the actor, which kActorProcessPrefix takes the process from.
constexpr MoveToR9 kActorToR9{ 0x4D, 0x89, 0xF1 };

using SetBreath = void (*)(RE::AIProcess*, float);
// The target of the replaced call. Set before the call is patched.
SetBreath g_setBreath = nullptr;

// Logs the first actor with stats under water on this thread.
void logThreadOnce()
{
	thread_local bool logged = false;
	if (!std::exchange(logged, true)) {
		SKSE::log::info("Breath duration: first actor with stats under water on thread {}",
			REX::W32::GetCurrentThreadId());
	}
}

// The actor's factor, or nullopt without stats of the actor.
std::optional<double> factorOf(const StatsService& service, RE::FormID actor)
{
	// Asked first, since a failed read builds its error's text.
	if (!service.hasActor(actor)) {
		return std::nullopt;
	}
	return breathFactor(service.breathDuration(actor).value_or(0.0));
}

// The actor's factor, or nullopt without a service or stats of the actor, as
// for most NPCs. Nothing may escape into the game, which would end it; what
// fails here leaves the breath as the game counts it.
std::optional<double> actorBreathFactor(RE::FormID actor)
{
	try {
		const auto factor = withService([&](const StatsService& service) { return factorOf(service, actor); });
		return factor.value_or(std::nullopt);
	} catch (const std::exception& error) {
		static std::atomic<bool> logged{ false };
		if (!logged.exchange(true)) {
			SKSE::log::error(
				"Breath duration: the factor of actor {:08X} failed: {}; its breath stays the game's (logged once)", actor,
				error.what());
		}
		return std::nullopt;
	}
}

// Replaces the call of kSetBreath, through a stub that passes the actor as the
// fourth argument; the call sets no third one.
void setBreath(RE::AIProcess* process, float seconds, std::uint64_t /*unset*/, const RE::Actor* actor)
{
	const auto* const high = process->high;
	if (high == nullptr) {
		g_setBreath(process, seconds);
		return;
	}
	BreathUpdate update{ .before = high->breathTimer, .game = seconds, .written = seconds, .factor = std::nullopt };
	if (update.game < update.before) {
		update.factor = actorBreathFactor(actor->GetFormID());
	}
	if (update.factor) {
		logThreadOnce();
		update.written = static_cast<float>(breathLeft(update.before, update.game, *update.factor));
	}
	g_setBreath(process, update.written);
	testLogBreath(*actor, update);
}

// Replaces the call and returns its offset in kActorUpdate.
std::expected<std::size_t, std::string> hookBreath(const AddressLookup& ids)
{
	if (const auto known = ids.require(std::array{ kActorUpdate, kSetBreath }); !known) {
		return std::unexpected(known.error());
	}
	const auto function = ids.find(kActorUpdate).value_or(0);
	const auto target = ids.find(kSetBreath).value_or(0);
	const auto code = testHidesSite(kActorUpdate.id()) ? std::span<const std::uint8_t>{} :
	                                                     codeAt(function, kActorUpdateScanLength);
	const auto calls = findCallsTo(code, function, target);
	if (calls.size() != 1) {
		return std::unexpected(std::format("the breath countdown ({}) was not found: it calls {} {} times, not once",
			kActorUpdate.id(), kSetBreath.id(), calls.size()));
	}
	// The stub passes r14 on as the actor, so a build that keeps the actor
	// elsewhere must not be patched.
	const auto actorCode = testHidesSite(kSetBreath.id()) ? std::span<const std::uint8_t>{} : code;
	const auto found = findCallAfter(actorCode, function, kActorProcessPrefix, target);
	if (!found) {
		return std::unexpected(std::format("the breath countdown ({}) does not take the process of an actor in r14: {}",
			kActorUpdate.id(), found.error()));
	}
	const auto call = function + found->offset;
	auto&      trampoline = SKSE::GetTrampoline();
	if (const auto room = checkTrampoline(trampoline, kBreathDurationTrampolineSize, std::array{ call + kNearCallLength });
		!room) {
		return std::unexpected(room.error());
	}
	g_setBreath = reinterpret_cast<SetBreath>(target);
	const auto stub = writeStub(trampoline, kActorToR9, reinterpret_cast<std::uintptr_t>(&setBreath));
	if (!writeNearCall(trampoline, call, stub)) {
		return std::unexpected(std::format("the breath countdown ({}) could not be written", kActorUpdate.id()));
	}
	return found->offset;
}
}

void installBreathDuration(const AddressLookup& ids)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn(
			"Breath duration: no stats service on thread {}, so nothing is hooked; every actor has the game's breath this "
			"session",
			thread);
		return;
	}
	const auto offset = hookBreath(ids);
	if (!offset) {
		SKSE::log::error("Breath duration: {}; every actor has the game's breath this session", offset.error());
		return;
	}
	SKSE::log::info("Breath duration: hooked the breath countdown at {} + {:#x}; installed on thread {}",
		kActorUpdate.id(), *offset, thread);
}
}
