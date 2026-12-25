#include "SkillXp.h"

#include "HookSites.h"
#include "Service.h"
#include "SkillTraining.h"
#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/skill_xp.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE). How they were found: docs/stats/PLAN.md, S3.
//
// PlayerCharacter::UseSkill, which every skill use goes through. It calls the
// skill XP routine as a use; Experience redirects that call.
constexpr REL::ID kUseSkill{ 40488 };
// The skill XP routine: computes the XP of a use, or takes that of a whole
// level (PlayerSkills::IncrementSkill, 41562), runs the perk entry on it, adds
// it, then levels the skill up and tells other code.
constexpr REL::ID kSkillXpRoutine{ 41561 };
// BGSEntryPoint::HandleEntryPoint. It is variadic; for Mod Skill Use it takes
// the address of the XP after the owner.
constexpr REL::ID kHandleEntryPoint{ 23526 };

// The functions are 0x2F and 0x3F0 bytes long on 1.7.104. The lengths only
// bound a scan; a match must still be unique.
constexpr std::size_t kUseSkillScanLength = 0x40;
constexpr std::size_t kSkillXpRoutineScanLength = 0x400;

// mov byte ptr [rsp + 0x28], 1 (a use); mov dword ptr [rsp + 0x20], eax:
// right before UseSkill's call of the routine.
constexpr std::array<std::uint8_t, 9> kUseCallPrefix{ 0xC6, 0x44, 0x24, 0x28, 0x01, 0x89, 0x44, 0x24, 0x20 };
// mov ecx, 0x16 (Mod Skill Use): right before the routine's perk entry call.
constexpr std::array<std::uint8_t, 5> kPerkEntryPrefix{ 0xB9,
	static_cast<std::uint8_t>(RE::BGSEntryPoint::ENTRY_POINT::kModSkillUse), 0x00, 0x00, 0x00 };

using SkillXpRoutine = void (*)(RE::PlayerCharacter::PlayerSkills*, RE::ActorValue, float, RE::TESForm*, std::uint32_t,
	bool, bool);
using HandleEntryPoint = void (*)(std::uint32_t, RE::Actor*, float*);
// The targets of the replaced calls. Set before the calls are patched.
SkillXpRoutine   g_skillXpRoutine = nullptr;
HandleEntryPoint g_handleEntryPoint = nullptr;
// Set once both calls are written. Until then, perkEntryCall() only calls its
// target, so the game's XP stays; the mark that useCall() sets has no effect
// then.
std::atomic<bool> g_installed{ false };

thread_local SkillUseMark<RE::ActorValue> t_use;

// Logs the thread of the first use of each path on this thread.
void logThreadOnce(SkillXpPath path)
{
	thread_local std::array<bool, 2> logged{};
	if (std::exchange(logged[static_cast<std::size_t>(std::to_underlying(path))], true)) {
		return;
	}
	SKSE::log::info("Skill XP ({}): first skill use on thread {}", pathText(path), REX::W32::GetCurrentThreadId());
}

void warnNotFinite(const SkillXpAward& award, const SkillUseFactor& factor)
{
	// Once per session: the cause, a modifier, is the same at every use.
	static std::atomic<bool> warned{ false };
	if (warned.exchange(true)) {
		return;
	}
	SKSE::log::warn(
		"Skill XP ({}): {} XP of {} times {} (learning bonus {}, modifiers x{}) is not finite; the XP stays as the "
		"game computed it (logged once)",
		pathText(award.path), award.after, award.skill, factor.value(), factor.learningBonus, factor.modifiers);
}

// Replaces UseSkill's call of the skill XP routine.
void useCall(RE::PlayerCharacter::PlayerSkills* skills, RE::ActorValue skill, float points, RE::TESForm* object,
	std::uint32_t action, bool isUse, bool hideNotification)
{
	const SkillUseMark<RE::ActorValue>::Scope use(t_use, skill);
	g_skillXpRoutine(skills, skill, points, object, action, isUse, hideNotification);
}

// Replaces the routine's Mod Skill Use call, for uses and whole levels.
void perkEntryCall(std::uint32_t entryPoint, RE::Actor* owner, float* xp)
{
	if (!g_installed) {
		g_handleEntryPoint(entryPoint, owner, xp);
		return;
	}
	const auto  use = t_use.take();
	const float before = *xp;
	g_handleEntryPoint(entryPoint, owner, xp);
	if (!use) {
		testLogSkillXpGrant({ .path = SkillXpPath::Vanilla, .skill = "a skill", .key = {}, .before = before, .after = *xp });
		return;
	}
	const auto key = vanillaSkillKey(*use);
	if (!key) {
		return;  // the routine computes XP only for the 18 skills
	}
	*xp = multiplySkillUseXp(
		{ .path = SkillXpPath::Vanilla, .skill = *key, .key = *key, .before = before, .after = *xp });
}

// The near call after prefix in the function at `address`.
std::expected<CodeCall, std::string> findCall(std::uintptr_t address, std::size_t length,
	std::span<const std::uint8_t> prefix)
{
	return findCallAfter(codeAt(address, length), address, prefix);
}

struct Addresses
{
	std::uintptr_t useSkill = 0;
	std::uintptr_t skillXpRoutine = 0;
	std::uintptr_t handleEntryPoint = 0;
};

// The addresses of the IDs above, or nullopt and a log line if one is missing.
std::optional<Addresses> findAddresses(const AddressLookup& ids)
{
	if (const auto known = ids.require(std::array{ kUseSkill, kSkillXpRoutine, kHandleEntryPoint }); !known) {
		SKSE::log::error("Skill XP: {}", known.error());
		return std::nullopt;
	}
	return Addresses{ .useSkill = *ids.find(kUseSkill),
		.skillXpRoutine = *ids.find(kSkillXpRoutine),
		.handleEntryPoint = *ids.find(kHandleEntryPoint) };
}

// Finds and checks both sites, then patches them. Returns false, and leaves
// the game's XP as it is, if one of them is not as expected or cannot be
// written.
bool installHooks(const AddressLookup& ids)
{
	const auto addresses = findAddresses(ids);
	if (!addresses) {
		return false;
	}
	const auto useSite = findCall(addresses->useSkill, kUseSkillScanLength, kUseCallPrefix);
	if (!useSite) {
		SKSE::log::error("Skill XP: the call of the skill XP routine in UseSkill ({}) was not found: {}", kUseSkill.id(),
			useSite.error());
		return false;
	}
	const auto perkSite = findCall(addresses->skillXpRoutine, kSkillXpRoutineScanLength, kPerkEntryPrefix);
	if (!perkSite) {
		SKSE::log::error("Skill XP: the Mod Skill Use call in the skill XP routine ({}) was not found: {}",
			kSkillXpRoutine.id(), perkSite.error());
		return false;
	}
	if (perkSite->target != addresses->handleEntryPoint) {
		SKSE::log::error(
			"Skill XP: the Mod Skill Use call at {} + {:#x} goes to {:#x}, not to HandleEntryPoint ({}, {:#x}); "
			"another plugin may have patched it",
			kSkillXpRoutine.id(), perkSite->offset, perkSite->target, kHandleEntryPoint.id(),
			addresses->handleEntryPoint);
		return false;
	}
	const auto useCallAt = addresses->useSkill + useSite->offset;
	const auto perkCallAt = addresses->skillXpRoutine + perkSite->offset;
	auto&      trampoline = SKSE::GetTrampoline();
	const auto room = checkTrampoline(trampoline, 2 * kNearCallJumpSize,
		std::array{ useCallAt + kNearCallLength, perkCallAt + kNearCallLength });
	if (!room) {
		SKSE::log::error("Skill XP: {}", room.error());
		return false;
	}

	// Any target of the use call is right: Experience puts its own function
	// there, which then calls the routine.
	g_skillXpRoutine = reinterpret_cast<SkillXpRoutine>(useSite->target);
	g_handleEntryPoint = reinterpret_cast<HandleEntryPoint>(perkSite->target);
	if (!writeNearCall(trampoline, perkCallAt, reinterpret_cast<std::uintptr_t>(&perkEntryCall))) {
		SKSE::log::error("Skill XP: the Mod Skill Use call at {} + {:#x} could not be written", kSkillXpRoutine.id(),
			perkSite->offset);
		return false;
	}
	if (!writeNearCall(trampoline, useCallAt, reinterpret_cast<std::uintptr_t>(&useCall))) {
		SKSE::log::error(
			"Skill XP: the use's call of the skill XP routine at {} + {:#x} could not be written; the hooked Mod Skill "
			"Use call only calls the game's function",
			kUseSkill.id(), useSite->offset);
		return false;
	}
	g_installed = true;
	SKSE::log::info("Skill XP: hooked the Mod Skill Use call at {} + {:#x}, which goes to HandleEntryPoint ({})",
		kSkillXpRoutine.id(), perkSite->offset, kHandleEntryPoint.id());
	SKSE::log::info("Skill XP: hooked the use's call of the skill XP routine at {} + {:#x}, which goes to {:#x}{}",
		kUseSkill.id(), useSite->offset, useSite->target,
		useSite->target == addresses->skillXpRoutine ? "" : " (redirected by another plugin)");
	return true;
}
}

std::string_view pathText(SkillXpPath path)
{
	return path == SkillXpPath::Vanilla ? "vanilla" : "CSF";
}

float multiplySkillUseXp(const SkillXpAward& award)
{
	logThreadOnce(award.path);
	const auto factor =
		withService([&](const StatsService& service) { return skillUseFactor(service, award.key); }).value_or(std::nullopt);
	if (!factor) {
		testLogSkillXpUse(award, std::nullopt, award.after);
		return award.after;
	}
	const auto scaled = scaledSkillXp(award.after, factor->value());
	if (!scaled) {
		warnNotFinite(award, *factor);
	}
	const float added = scaled.value_or(award.after);
	testLogSkillXpUse(award, factor, added);
	return added;
}

void installSkillXpHooks(const AddressLookup& ids)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn(
			"Skill XP: no stats service on thread {}, so nothing is hooked; the learning bonus and the skill XP "
			"modifiers are off for vanilla skills this session",
			thread);
		return;
	}
	if (!installHooks(ids)) {
		SKSE::log::error(
			"Skill XP: the hooks are not installed; the learning bonus and the skill XP modifiers are off for vanilla "
			"skills this session");
		return;
	}
	SKSE::log::info(
		"Skill XP: the learning bonus and the skill XP modifiers are on for vanilla skills; installed on "
		"thread {}",
		thread);
}
}
