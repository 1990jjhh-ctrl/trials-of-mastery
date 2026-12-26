#include "DamageRedirection.h"

#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/call_mark.h"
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
#include <string_view>
#include <utility>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE). How they were found: docs/stats/PLAN.md, S4.
//
// Actor::DoDamage(target, damage, source, dontAdjustDifficulty), which all
// Health damage but that of scripts and the console goes through. It applies
// the difficulty multiplier, then changes Health.
constexpr REL::ID kDoDamage{ 37335 };
// Actor::ProcessHit(target, HitData&): every hit of a weapon, a projectile, an
// explosion or a trap.
constexpr REL::ID kProcessHit{ 38586 };
// ValueModifierEffect::ModifyActorValue(target, value, actorValue), which the
// absorb, dual, accumulating and peak effects use too.
constexpr REL::ID kModifyActorValue{ 35086 };
// Changes an actor value with a cause: (actor, modifier, actorValue, delta,
// cause). It also kills the actor whose Health it takes to 0.
constexpr REL::ID kChangeActorValue{ 38468 };

// mov edx, 2 (the damage modifier); movaps xmm3, xmm6 (-damage); mov [rsp +
// 0x20], rdi (source); mov rcx, rbx; lea r8d, [rdx + 0x16] (Health): right
// before DoDamage's change of Health.
constexpr std::array<std::uint8_t, 20> kHealthCallPrefix{ 0xBA, 0x02, 0x00, 0x00, 0x00, 0x0F, 0x28, 0xDE, 0x48, 0x89,
	0x7C, 0x24, 0x20, 0x48, 0x8B, 0xCB, 0x44, 0x8D, 0x42, 0x16 };
// xor r9d, r9d (dontAdjustDifficulty false); mov r8, rbx (attacker); movaps
// xmm1, xmm10 (damage); mov rcx, r15 (target): right before ProcessHit's call
// of DoDamage. r13 holds the HitData for the whole function.
constexpr std::array<std::uint8_t, 13> kHitCallPrefix{ 0x45, 0x33, 0xC9, 0x4C, 0x8B, 0xC3, 0x41, 0x0F, 0x28, 0xCA,
	0x49, 0x8B, 0xCF };
// xor r9d, r9d (dontAdjustDifficulty false); mov r8, rbx (caster); movaps xmm1,
// xmm6 (damage); mov rcx, r14 (target): right before ModifyActorValue's call of
// DoDamage. rdi holds the effect for the whole function.
constexpr std::array<std::uint8_t, 12> kMagicCallPrefix{ 0x45, 0x33, 0xC9, 0x4C, 0x8B, 0xC3, 0x0F, 0x28, 0xCE, 0x49,
	0x8B, 0xCE };

// A call to replace. The scan length is that of the function on 1.7.104.
struct Site
{
	std::string_view              name;
	REL::ID                       function;
	std::size_t                   scanLength;
	std::span<const std::uint8_t> prefix;
	REL::ID                       target;
};

constexpr Site kHealthSite{ "the change of Health in DoDamage", kDoDamage, 0x1D0, kHealthCallPrefix, kChangeActorValue };
constexpr Site kHitSite{ "the call of DoDamage for a hit", kProcessHit, 0x11E0, kHitCallPrefix, kDoDamage };
constexpr Site kMagicSite{ "the call of DoDamage for a magic effect", kModifyActorValue, 0x350, kMagicCallPrefix,
	kDoDamage };

// mov r9, r13 and mov r9, rdi.
constexpr MoveToR9 kHitDataToR9{ 0x4D, 0x89, 0xE9 };
constexpr MoveToR9 kEffectToR9{ 0x49, 0x89, 0xF9 };

using DoDamage = bool (*)(RE::Actor*, float, RE::Actor*, bool);
using ChangeActorValue = void (*)(RE::Actor*, RE::ACTOR_VALUE_MODIFIER, RE::ActorValue, float, RE::Actor*);
// The targets of the replaced calls. Set before the calls are patched.
DoDamage         g_doDamage = nullptr;
ChangeActorValue g_changeActorValue = nullptr;
// Set once all three calls are written. Until then, the replacements only call
// these targets, so hooks installed in part leave the damage as it is.
std::atomic<bool> g_installed{ false };

// The damage a call of DoDamage is about to deal on this thread. The target
// tells it from a call for another actor made before DoDamage gets to Health,
// as another plugin's hook might; the game makes none there.
struct MarkedDamage
{
	DamageKind       kind = DamageKind::Physical;
	const RE::Actor* target = nullptr;
};
using DamageMark = CallMark<MarkedDamage>;
thread_local DamageMark t_damage;

// Whether the game resists the effect with Resist Poison: the test of
// Actor::CheckResistance (38737; Stats plan, S6a). Weapon poisons, bites and
// poisoned weapons of creatures are poison items; the spit of spiders and
// chaurus is an ordinary spell whose effect names the resistance.
bool isPoison(const RE::ActiveEffect& effect)
{
	const auto* const base = effect.GetBaseObject();
	return (effect.spell != nullptr && effect.spell->IsPoison()) ||
	       (base != nullptr && base->data.resistVariable == RE::ActorValue::kPoisonResist);
}

// Logs the thread of the first split of each kind on this thread.
void logThreadOnce(DamageKind kind)
{
	thread_local std::array<bool, 2> logged{};
	if (std::exchange(logged[static_cast<std::size_t>(std::to_underlying(kind))], true)) {
		return;
	}
	SKSE::log::info("Damage redirection: first {} damage to an actor with stats on thread {}", damageKindText(kind),
		REX::W32::GetCurrentThreadId());
}

// The actor's share, or nullopt without stats of the actor.
std::optional<double> shareOf(const StatsService& service, RE::FormID actor)
{
	// Asked first, since a failed read builds its error's text.
	if (!service.hasActor(actor)) {
		return std::nullopt;
	}
	return service.damageRedirectionShare(actor).value_or(0.0);
}

// The actor's share, or nullopt without a service or stats of the actor, as
// for most NPCs. Nothing may escape into the game, which would end it; what
// fails here leaves the damage whole.
std::optional<double> redirectionShare(RE::FormID actor)
{
	try {
		return withService([&](const StatsService& service) { return shareOf(service, actor); }).value_or(std::nullopt);
	} catch (const std::exception& error) {
		static std::atomic<bool> logged{ false };
		if (!logged.exchange(true)) {
			SKSE::log::error(
				"Damage redirection: the share of actor {:08X} failed: {}; its damage is not redirected "
				"(logged once)",
				actor, error.what());
		}
		return std::nullopt;
	}
}

// Takes the actor's share of the damage out of the pool of its kind.
RedirectedDamage redirect(RE::Actor& actor, DamageKind kind, float damage)
{
	const auto share = redirectionShare(actor.GetFormID());
	if (!share) {
		return { .kind = kind, .share = std::nullopt, .damage = damage, .toHealth = damage };
	}
	logThreadOnce(kind);
	const auto  pool = kind == DamageKind::Physical ? RE::ActorValue::kStamina : RE::ActorValue::kMagicka;
	auto* const values = actor.AsActorValueOwner();
	const float available = values->GetActorValue(pool);
	const auto  split = splitDamage(damage, *share, available);
	const auto  fromPool = static_cast<float>(split.fromPool);
	if (fromPool > 0.0F) {
		// What DamageActorValue() does for a pool, without its ID lookup. It
		// does not go through DoDamage, so it is not redirected itself.
		values->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, pool, -fromPool);
	}
	return { .kind = kind,
		.share = share,
		.damage = damage,
		.available = available,
		.fromPool = fromPool,
		.toHealth = static_cast<float>(split.toHealth) };
}

// Replaces DoDamage's change of Health. The mark ends here, before anything
// else runs, so damage that the pool's change or the Health change leads to in
// turn is not taken for the marked one.
void healthCall(RE::Actor* actor, RE::ACTOR_VALUE_MODIFIER modifier, RE::ActorValue value, float delta,
	RE::Actor* source)
{
	if (!g_installed) {
		g_changeActorValue(actor, modifier, value, delta, source);
		return;
	}
	const auto       mark = t_damage.take();
	RedirectedDamage damage{ .kind = std::nullopt, .share = std::nullopt, .damage = -delta, .toHealth = -delta };
	if (mark && mark->target == actor) {
		damage = redirect(*actor, mark->kind, -delta);
	}
	g_changeActorValue(actor, modifier, value, -damage.toHealth, source);
	testLogDamage(*actor, source, damage);
}

// Replaces ProcessHit's call of DoDamage, through a stub that passes the
// HitData where the game passes dontAdjustDifficulty, which is false there.
bool hitCall(RE::Actor* target, float damage, RE::Actor* attacker, const RE::HitData* hit)
{
	if (!g_installed) {
		return g_doDamage(target, damage, attacker, false);
	}
	const DamageMark::Scope scope(t_damage, MarkedDamage{ .kind = DamageKind::Physical, .target = target });
	testLogHit(*hit);
	return g_doDamage(target, damage, attacker, false);
}

// Replaces ModifyActorValue's call of DoDamage, likewise with the effect.
bool magicCall(RE::Actor* target, float damage, RE::Actor* caster, const RE::ActiveEffect* effect)
{
	if (!g_installed) {
		return g_doDamage(target, damage, caster, false);
	}
	const bool              poison = isPoison(*effect);
	const DamageMark::Scope scope(t_damage,
		poison ? std::nullopt : std::optional{ MarkedDamage{ .kind = DamageKind::Magic, .target = target } });
	testLogEffect(*effect, poison);
	return g_doDamage(target, damage, caster, false);
}

// Finds the site's call and checks that it goes to its target. Fails with the
// reason for the log.
std::expected<std::uintptr_t, std::string> findSite(const AddressLookup& ids, const Site& site)
{
	const auto function = ids.find(site.function);
	const auto target = ids.find(site.target);
	if (!function || !target) {
		return std::unexpected("the Address Library lacks its IDs");
	}
	const auto code = testHidesSite(site.function.id()) ? std::span<const std::uint8_t>{} : codeAt(*function, site.scanLength);
	const auto call = findCallAfter(code, *function, site.prefix, *target);
	if (!call) {
		return std::unexpected(std::format("{} ({}) was not found: {}", site.name, site.function.id(), call.error()));
	}
	return *function + call->offset;
}

// The addresses of the calls to replace.
struct Calls
{
	std::uintptr_t health = 0;
	std::uintptr_t hit = 0;
	std::uintptr_t magic = 0;
};

std::expected<Calls, std::string> findCalls(const AddressLookup& ids)
{
	if (const auto known = ids.require(std::array{ kDoDamage, kProcessHit, kModifyActorValue, kChangeActorValue }); !known) {
		return std::unexpected(known.error());
	}
	const auto health = findSite(ids, kHealthSite);
	if (!health) {
		return std::unexpected(health.error());
	}
	const auto hit = findSite(ids, kHitSite);
	if (!hit) {
		return std::unexpected(hit.error());
	}
	const auto magic = findSite(ids, kMagicSite);
	if (!magic) {
		return std::unexpected(magic.error());
	}
	return Calls{ .health = *health, .hit = *hit, .magic = *magic };
}

std::expected<void, std::string> writeCalls(const Calls& calls)
{
	auto& trampoline = SKSE::GetTrampoline();
	if (const auto room = checkTrampoline(trampoline, kDamageRedirectionTrampolineSize,
			std::array{ calls.health + kNearCallLength, calls.hit + kNearCallLength, calls.magic + kNearCallLength });
		!room) {
		return room;
	}
	const auto hitStub = writeStub(trampoline, kHitDataToR9, reinterpret_cast<std::uintptr_t>(&hitCall));
	const auto effectStub = writeStub(trampoline, kEffectToR9, reinterpret_cast<std::uintptr_t>(&magicCall));
	struct Write
	{
		const Site&    site;
		std::uintptr_t call;
		std::uintptr_t replacement;
	};
	const std::array writes{ Write{ kHealthSite, calls.health, reinterpret_cast<std::uintptr_t>(&healthCall) },
		Write{ kHitSite, calls.hit, hitStub }, Write{ kMagicSite, calls.magic, effectStub } };
	for (const auto& write : writes) {
		if (!writeNearCall(trampoline, write.call, write.replacement)) {
			return std::unexpected(std::format(
				"{} ({}) could not be written; the calls written before it only call the "
				"game's functions",
				write.site.name, write.site.function.id()));
		}
	}
	return {};
}

std::expected<Calls, std::string> installHooks(const AddressLookup& ids)
{
	const auto calls = findCalls(ids);
	if (!calls) {
		return calls;
	}
	g_doDamage = reinterpret_cast<DoDamage>(ids.find(kDoDamage).value_or(0));
	g_changeActorValue = reinterpret_cast<ChangeActorValue>(ids.find(kChangeActorValue).value_or(0));
	if (const auto written = writeCalls(*calls); !written) {
		return std::unexpected(written.error());
	}
	g_installed = true;
	return calls;
}
}

std::string_view damageKindText(DamageKind kind)
{
	return kind == DamageKind::Physical ? "physical" : "magic";
}

void installDamageRedirection(const AddressLookup& ids)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn(
			"Damage redirection: no stats service on thread {}, so nothing is hooked; no damage is redirected this "
			"session",
			thread);
		return;
	}
	const auto calls = installHooks(ids);
	if (!calls) {
		SKSE::log::error("Damage redirection: {}; no damage is redirected this session", calls.error());
		return;
	}
	const auto offset = [&](std::uintptr_t call, REL::ID function) { return call - ids.find(function).value_or(0); };
	SKSE::log::info(
		"Damage redirection: hooked the change of Health at {} + {:#x}, the hits at {} + {:#x} and the magic effects at "
		"{} + {:#x}; installed on thread {}",
		kDoDamage.id(), offset(calls->health, kDoDamage), kProcessHit.id(), offset(calls->hit, kProcessHit),
		kModifyActorValue.id(), offset(calls->magic, kModifyActorValue), thread);
}
}
