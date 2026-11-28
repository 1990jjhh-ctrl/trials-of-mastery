#include "AvApplier.h"

#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tom::stats
{
namespace
{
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
	constexpr auto permanent = RE::ACTOR_VALUE_MODIFIER::kPermanent;
	const float    before = actor.GetActorValueModifier(permanent, *actorValue);
	actor.AsActorValueOwner()->ModActorValue(permanent, *actorValue, amount);
	SKSE::log::info("AvDelta {}: actor {:08X} {} {:+} applied on thread {}, permanent modifier {} -> {}", cause, id,
		change.actorValue, change.delta, REX::W32::GetCurrentThreadId(), before,
		actor.GetActorValueModifier(permanent, *actorValue));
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
}
}

void applyAvDeltas(std::string_view cause, const AvDeltasByActor& deltas)
{
	for (const auto& [id, changes] : deltas) {
		applyToActor(cause, id, changes);
	}
}
}
