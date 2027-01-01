// The test hooks of TestHooks.h in a build without TOM_STATS_TEST_HOOKS: none.

#include "TestHooks.h"

#include "tom/stats/core/kept_record.h"

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace tom::stats
{
void testLogBuild() {}

void testAfterLoad() {}

void testLogPlayer(std::string_view /*when*/) {}

std::uint32_t testStatsRecordVersion()
{
	return kStatsRecordVersion;
}

void testLogActorValues(std::string_view /*when*/, RE::Actor& /*actor*/) {}

void testLogSkillXpUse(const SkillXpAward& /*award*/, const std::optional<SkillUseFactor>& /*factor*/,
	float /*added*/)
{}

void testLogSkillXpGrant(const SkillXpAward& /*award*/) {}

void testLogHit(const RE::HitData& /*hit*/) {}

void testLogEffect(const RE::ActiveEffect& /*effect*/, bool /*poison*/) {}

void testLogDamage(RE::Actor& /*actor*/, const RE::Actor* /*source*/, const RedirectedDamage& /*damage*/) {}

void testLogWeaponCrit(const RE::Actor& /*attacker*/, const RE::Actor* /*target*/,
	const RE::TESObjectWEAP* /*weapon*/, const WeaponCrit& /*crit*/)
{}

void testLogSpellCrit(const RE::ActiveEffect& /*effect*/, const RE::Actor& /*caster*/,
	const RE::TESObjectREFR* /*target*/, const SpellCrit& /*crit*/)
{}

void testLogBreath(const RE::Actor& /*actor*/, const BreathUpdate& /*update*/) {}

void testLogFall(RE::Actor& /*actor*/, const MitigatedFall& /*fall*/) {}

void testLogBox(const MessageBox& /*box*/, const RE::MessageBoxData& /*data*/) {}

void testLogBoxAnswer(std::string_view /*name*/, std::size_t /*button*/) {}

void testLogBoxUnanswered(std::string_view /*name*/) {}

void testLogKey(const RE::ButtonEvent& /*button*/, std::uint32_t /*keyCode*/, const KeyContext& /*context*/) {}

void testLogMenuMouse(const RE::MenuCursor& /*cursor*/, const RE::GFxMovieView& /*movie*/) {}

void testLogMenuFit(const MenuView& /*view*/, std::size_t /*arguments*/, const RE::GFxMovieView& /*movie*/) {}

void testLogMenuPage(const MenuView& /*view*/, const RE::GFxMovieView& /*movie*/) {}

void testLogMenuAnswer(std::size_t /*button*/, std::chrono::milliseconds /*shownFor*/,
	const RE::GFxMovieView& /*movie*/)
{}

void testRegisterStatMenu() {}

std::size_t testMaxButtons(std::size_t asked)
{
	return asked;
}

void testHookCritRoll(const AddressLookup& /*ids*/) {}

std::size_t testTrampolineSize()
{
	return 0;
}

void testRegisterCsfCommands() {}

std::filesystem::path testAddressLibrary(const std::filesystem::path& real)
{
	return real;
}

bool testMissesId(std::uint64_t /*id*/)
{
	return false;
}

std::optional<TrampolineMemory> testTrampolineMemory(std::string_view /*module*/, const TrampolineMemory& asked)
{
	return asked;
}

bool testFailsWrite(std::uintptr_t /*call*/)
{
	return false;
}

bool testHidesSite(std::uint64_t /*function*/)
{
	return false;
}

bool testHidesSkillIds()
{
	return false;
}

bool testHoldsLevelUps()
{
	return false;
}

bool testLosesMenuHide()
{
	return false;
}
}
