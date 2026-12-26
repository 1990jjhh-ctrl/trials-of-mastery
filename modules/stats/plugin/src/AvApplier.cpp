#include "AvApplier.h"

#include "HookSites.h"
#include "Serialization.h"
#include "TestHooks.h"

#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tom::stats
{
namespace
{
// Set by prepareAvDeltaLog(), read on any thread.
std::atomic<bool> g_readsModifiers{ false };

// The actor value the game knows by that name, or nullopt.
std::optional<RE::ActorValue> actorValueNamed(const std::string& name)
{
	// An unknown name gives kNone, which is -1.
	const auto value = RE::ActorValueList::LookupActorValueByName(name.c_str());
	const auto index = std::to_underlying(value);
	if (index < 0 || index >= std::to_underlying(RE::ActorValue::kTotal)) {
		return std::nullopt;
	}
	return value;
}

// The actor value's permanent modifier, for the log.
std::string permanentModifier(const RE::Actor& actor, RE::ActorValue actorValue)
{
	if (!g_readsModifiers) {
		return "unread";
	}
	return std::format("{}", actor.GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, actorValue));
}

// Adds the AvDelta to the actor value's permanent modifier and logs it.
void applyDelta(std::string_view cause, RE::Actor& actor, const AvDelta& change)
{
	const RE::FormID id = actor.GetFormID();
	const auto       actorValue = actorValueNamed(change.actorValue);
	if (!actorValue) {
		SKSE::log::error("AvDelta {}: actor {:08X} {} {:+} not applied: the game has no actor value of that name", cause,
			id, change.actorValue, change.delta);
		return;
	}
	// The game holds actor values as floats.
	const auto amount = static_cast<float>(change.delta);
	if (!std::isfinite(amount)) {
		SKSE::log::error("AvDelta {}: actor {:08X} {} {:+} not applied: too large for the game", cause, id,
			change.actorValue, change.delta);
		return;
	}
	const std::string before = permanentModifier(actor, *actorValue);
	actor.AsActorValueOwner()->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, *actorValue, amount);
	SKSE::log::info("AvDelta {}: actor {:08X} {} {:+} applied on thread {}, permanent modifier {} -> {}", cause, id,
		change.actorValue, change.delta, REX::W32::GetCurrentThreadId(), before,
		permanentModifier(actor, *actorValue));
}

void logNotApplied(std::string_view cause, RE::FormID id, const std::vector<AvDelta>& deltas)
{
	for (const auto& delta : deltas) {
		SKSE::log::info(
			"AvDelta {}: actor {:08X} {} {:+} not applied, the save's STAT record is kept (its stats are not saved "
			"this session)",
			cause, id, delta.actorValue, delta.delta);
	}
}

void applyToActor(std::string_view cause, RE::FormID id, const std::vector<AvDelta>& deltas)
{
	auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
	if (actor == nullptr) {
		for (const auto& delta : deltas) {
			SKSE::log::warn("AvDelta {}: actor {:08X} {} {:+} not applied: the actor is not in this game", cause, id,
				delta.actorValue, delta.delta);
		}
		return;
	}
	for (const auto& delta : deltas) {
		applyDelta(cause, *actor, delta);
	}
	testLogActorValues(cause, *actor);
}
}

void prepareAvDeltaLog(const AddressLookup& ids)
{
	const auto known = ids.require(std::array{ library_ids::kGetActorValueModifier });
	if (!known) {
		SKSE::log::warn("AvDeltas: {}; they are applied, but the log does not show the permanent modifiers",
			known.error());
	}
	g_readsModifiers = known.has_value();
}

void applyAvDeltas(std::string_view cause, const AvDeltasByActor& deltas)
{
	// While the save's STAT record is kept, this session's stats are not
	// saved, but the game's permanent modifiers are: changed, they would no
	// longer match the kept record's contributions.
	const bool kept = keepsStatsRecord();
	for (const auto& [id, changes] : deltas) {
		if (kept) {
			logNotApplied(cause, id, changes);
			continue;
		}
		applyToActor(cause, id, changes);
	}
}
}
