#include "CritChance.h"

#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/effects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <limits>
#include <mutex>
#include <optional>
#include <random>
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

// ActiveEffect::AdjustForPerks(caster, target), and the one of the dual
// effects, which calls it.
constexpr REL::ID kAdjustForPerks{ 34053 };
constexpr REL::ID kDualAdjustForPerks{ 34316 };

using HandleEntryPoint = void (*)(std::uint32_t, RE::Actor*, RE::TESObjectWEAP*, RE::Actor*, float*);
// The target of the replaced call. Set before the call is patched.
HandleEntryPoint g_handleEntryPoint = nullptr;

using AdjustForPerks = void (*)(RE::ActiveEffect*, RE::TESObjectREFR*, RE::MagicTarget*);
// The classes of the effects that can take Health. Their virtual tables begin
// with AdjustForPerks.
enum class EffectClass : std::size_t
{
	ValueModifier,
	Accumulating,
	Peak,
	Dual,
	Absorb,
};
constexpr std::size_t kEffectClasses = 5;
// The functions the hooks replaced, by class. Set before the virtual tables
// are patched.
std::array<AdjustForPerks, kEffectClasses> g_adjustForPerks{};
// Set once every class is hooked. Until then, the replacements only call the
// functions they replaced, so hooks installed in part change nothing.
std::atomic<bool> g_spellCritsInstalled{ false };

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
	double    spellMultiplier = 1.0;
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
		return ActorCrit{ .parts = service.critParts(actor, kind).value_or(CritParts{}), .cap = service.critChanceCap(), .spellMultiplier = service.spellCritMultiplier() };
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

CritTerms termsOf(const ActorCrit& crit)
{
	return { .bonus = crit.parts.bonus, .penalty = crit.parts.penalty, .cap = crit.cap };
}

// The chance the attacker's crits make of the one the game computed, both in
// percent.
WeaponCrit weaponCrit(const RE::Actor& attacker, const RE::TESObjectWEAP* weapon, float game)
{
	const double scale = weapon != nullptr ? weaponCritScale(weapon->criticalData.prcntMult) : 1.0;
	const auto   crit = critOf(attacker.GetFormID(), CritKind::Physical);
	if (!crit) {
		return { .terms = std::nullopt, .scale = scale, .game = game, .total = game };
	}
	return { .terms = termsOf(*crit),
		.scale = scale,
		.game = game,
		.total = static_cast<float>(totalCritChance(game, crit->parts, scale, crit->cap)) };
}

// Replaces the call of the target's Mod Enemy Critical Hit Chance.
void lastPerkCall(std::uint32_t entryPoint, RE::Actor* target, RE::TESObjectWEAP* weapon, RE::Actor* attacker,
	float* chance)
{
	g_handleEntryPoint(entryPoint, target, weapon, attacker, chance);
	if (attacker != nullptr) {
		guarded(CritKind::Physical, [&] {
			const auto crit = weaponCrit(*attacker, weapon, *chance);
			*chance = crit.total;
			testLogWeaponCrit(*attacker, target, weapon, crit);
		});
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

// Whether the effect takes Health.
bool damagesHealth(const RE::ValueModifierEffect& effect)
{
	const auto* const base = effect.GetBaseObject();
	return effect.actorValue == RE::ActorValue::kHealth && base != nullptr && base->IsDetrimental() &&
	       effect.magnitude > 0.0F;
}

// Whether the effect comes from a spell or a staff cast from a hand. Hazards,
// the crit effects of weapons and what the game casts by itself have another
// casting source; weapon enchantments, poisons and scrolls are other types of
// magic items. The area effects of an explosion, as of Fireball or a rune, have
// the left hand as their source, whichever hand cast the spell.
bool isCastFromHand(const RE::ActiveEffect& effect)
{
	using Source = RE::MagicSystem::CastingSource;
	using Type = RE::MagicSystem::SpellType;
	if (effect.spell == nullptr ||
		(effect.castingSource != Source::kLeftHand && effect.castingSource != Source::kRightHand)) {
		return false;
	}
	const auto type = effect.spell->GetSpellType();
	return type == Type::kSpell || type == Type::kStaffEnchantment;
}

// A random number from 0 up to 100.
double rollPercent()
{
	thread_local std::mt19937              generator{ std::random_device{}() };
	std::uniform_real_distribution<double> distribution{ 0.0, 100.0 };
	return distribution(generator);
}

// Multiplies the Health damage of the effect, which it deals at once or at
// every tick. Leaves it as it is if a float cannot hold the product.
void multiplyHealthDamage(RE::ValueModifierEffect& effect, EffectClass effectClass, double multiplier)
{
	const double magnitude = effect.magnitude * multiplier;
	if (magnitude > (std::numeric_limits<float>::max)()) {
		return;
	}
	effect.magnitude = static_cast<float>(magnitude);
	if (effectClass != EffectClass::Dual) {
		return;
	}
	// A dual effect changes its second value, such as Stamina for frost, by
	// the magnitude times this weight. Only Health damage crits (ST-13).
	auto& dual = static_cast<RE::DualValueModifierEffect&>(effect);
	if (dual.GetAdditionalActorValue() != RE::ActorValue::kHealth) {
		dual.secondaryAVWeight = static_cast<float>(dual.secondaryAVWeight / multiplier);
	}
}

// Rolls the crit of a new effect, whose perks are applied.
SpellCrit rollSpellCrit(RE::ValueModifierEffect& effect, EffectClass effectClass, const RE::Actor& caster,
	RE::MagicTarget& target)
{
	SpellCrit result{ .outcome = SpellOutcome::NoHealthDamage, .before = effect.magnitude };
	if (!damagesHealth(effect)) {
		return result;
	}
	if (target.GetTargetStatsObject() == &caster) {
		result.outcome = SpellOutcome::OwnHealth;
		return result;
	}
	if (!isCastFromHand(effect)) {
		result.outcome = SpellOutcome::NotFromHand;
		return result;
	}
	const auto crit = critOf(caster.GetFormID(), CritKind::Magic);
	if (!crit) {
		result.outcome = SpellOutcome::NoStats;
		return result;
	}
	result.outcome = SpellOutcome::Rolled;
	result.terms = termsOf(*crit);
	result.chance = totalCritChance(0.0, crit->parts, 1.0, crit->cap);
	result.roll = rollPercent();
	result.multiplier = crit->spellMultiplier;
	if (result.roll < result.chance) {
		multiplyHealthDamage(effect, effectClass, result.multiplier);
	}
	return result;
}

// Replaces AdjustForPerks of the class.
template <EffectClass Class>
void adjustForPerks(RE::ActiveEffect* effect, RE::TESObjectREFR* casterReference, RE::MagicTarget* target)
{
	g_adjustForPerks[std::to_underlying(Class)](effect, casterReference, target);
	const auto* const caster = casterReference != nullptr ? casterReference->As<RE::Actor>() : nullptr;
	if (g_spellCritsInstalled && caster != nullptr && target != nullptr) {
		guarded(CritKind::Magic, [&] {
			const auto crit = rollSpellCrit(static_cast<RE::ValueModifierEffect&>(*effect), Class, *caster, *target);
			testLogSpellCrit(*effect, *caster, target->GetTargetStatsObject(), crit);
		});
	}
}

// A virtual table to patch, in the order of EffectClass.
struct EffectTable
{
	std::string_view name;
	REL::ID          table;
	REL::ID          target;
	AdjustForPerks   replacement;
};
constexpr std::array<EffectTable, kEffectClasses> kEffectTables{
	EffectTable{ "ValueModifierEffect", REL::ID{ 206143 }, kAdjustForPerks, &adjustForPerks<EffectClass::ValueModifier> },
	EffectTable{ "AccumulatingValueModifierEffect", REL::ID{ 205803 }, kAdjustForPerks,
		&adjustForPerks<EffectClass::Accumulating> },
	EffectTable{ "PeakValueModifierEffect", REL::ID{ 206014 }, kAdjustForPerks, &adjustForPerks<EffectClass::Peak> },
	EffectTable{ "DualValueModifierEffect", REL::ID{ 205876 }, kDualAdjustForPerks, &adjustForPerks<EffectClass::Dual> },
	EffectTable{ "AbsorbEffect", REL::ID{ 205801 }, kAdjustForPerks, &adjustForPerks<EffectClass::Absorb> },
};

// "SomePlugin.dll + 0x1234" for an address in a loaded module.
std::string moduleOffset(std::uintptr_t address)
{
	REX::W32::MEMORY_BASIC_INFORMATION region{};
	std::array<char, 260>              path{};
	if (REX::W32::VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) == 0 ||
		region.allocationBase == nullptr ||
		REX::W32::GetModuleFileNameA(static_cast<REX::W32::HMODULE>(region.allocationBase), path.data(),
			static_cast<std::uint32_t>(path.size() - 1)) == 0) {
		return std::format("{:#x}, in no module", address);
	}
	const std::string_view file{ path.data() };
	return std::format("{} + {:#x}", file.substr(file.find_last_of('\\') + 1),
		address - reinterpret_cast<std::uintptr_t>(region.allocationBase));
}

// Checks that every class has the game's function, then replaces them all.
std::expected<void, std::string> hookEffectTables(const AddressLookup& ids)
{
	std::array<REL::ID, kEffectClasses + 2> needed{ kAdjustForPerks, kDualAdjustForPerks };
	std::ranges::transform(kEffectTables, needed.begin() + 2, &EffectTable::table);
	if (const auto known = ids.require(needed); !known) {
		return known;
	}
	for (std::size_t i = 0; i < kEffectClasses; ++i) {
		const auto& table = kEffectTables[i];
		const auto  target = ids.find(table.target).value_or(0);
		const auto  held = testHidesSite(table.table.id()) ? 0 : readSlot(ids.find(table.table).value_or(0));
		if (held != target) {
			return std::unexpected(std::format("AdjustForPerks of {} ({}) is {}, not the game's {}", table.name,
				table.table.id(), moduleOffset(held), table.target.id()));
		}
		g_adjustForPerks[i] = reinterpret_cast<AdjustForPerks>(target);
	}
	for (const auto& table : kEffectTables) {
		if (!writeSlot(ids.find(table.table).value_or(0), reinterpret_cast<std::uintptr_t>(table.replacement))) {
			return std::unexpected(std::format(
				"AdjustForPerks of {} ({}) could not be replaced; the ones replaced before it only call the game's "
				"functions",
				table.name, table.table.id()));
		}
	}
	g_spellCritsInstalled = true;
	return {};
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
constexpr std::string_view kSpellsOff = "spells do not crit";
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
	testHookCritRoll(ids);
}

void installSpellCrits(const AddressLookup& ids)
{
	if (!hasService(kSpellsOff)) {
		return;
	}
	if (const auto hooked = hookEffectTables(ids); !hooked) {
		SKSE::log::error("Crit chance: {}; {} this session", hooked.error(), kSpellsOff);
		return;
	}
	std::string names;
	for (const auto& table : kEffectTables) {
		names += std::format("{}{} ({})", names.empty() ? "" : ", ", table.name, table.table.id());
	}
	SKSE::log::info("Crit chance: replaced AdjustForPerks, the game's own until now, of {}; installed on thread {}", names,
		REX::W32::GetCurrentThreadId());
}
}
