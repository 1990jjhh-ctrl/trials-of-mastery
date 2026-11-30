// The factor on the XP of a skill use (Stats plan, G6).
#include "tom/stats/core/skill_xp.h"

#include "stats_service_fixture.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

using Catch::Matchers::WithinRel;
using tom::stats::scaledSkillXp;
using tom::stats::SkillUseFactor;
using tom::stats::skillUseFactor;
using tom::stats::SkillUseMark;
using tom::stats::StatsService;
using tom::stats::XpModifierKind;

using namespace service_test;

namespace
{
using Mark = SkillUseMark<int>;

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr float  kMaxXp = std::numeric_limits<float>::max();

// END's learning curve of the fixture has a slope of 0.01.
StatsService serviceWithEnd(std::int32_t modifier)
{
	StatsService stats = service();
	REQUIRE(stats.addActor(kPlayer, "ImperialRace"));
	REQUIRE(stats.setModifier(kPlayer, kEnd, "Test", modifier));
	return stats;
}
}

TEST_CASE("the factor of a use is the learning bonus times the skill's modifiers", "[skill_xp]")
{
	StatsService stats = serviceWithEnd(50);
	REQUIRE(stats.setXpModifier("Professions", XpModifierKind::SkillXp, "OneHanded", 0.2));
	REQUIRE(stats.setXpModifier("Mastery", XpModifierKind::SkillXp, "OneHanded", -0.5));

	const auto oneHanded = skillUseFactor(stats, "OneHanded");
	REQUIRE(oneHanded);
	CHECK_THAT(oneHanded->value(), WithinRel(1.5 * 1.2 * 0.5));

	const auto alteration = skillUseFactor(stats, "Alteration");
	REQUIRE(alteration);
	CHECK_THAT(alteration->value(), WithinRel(1.5));
}

TEST_CASE("a skill without a key gets the learning bonus alone", "[skill_xp]")
{
	StatsService stats = serviceWithEnd(50);
	REQUIRE(stats.setXpModifier("Professions", XpModifierKind::SkillXp, "OneHanded", 0.2));

	const auto factor = skillUseFactor(stats, std::nullopt);

	REQUIRE(factor);
	CHECK_THAT(factor->value(), WithinRel(1.5));
}

TEST_CASE("only the player's stats change the factor", "[skill_xp]")
{
	StatsService stats = serviceWithEnd(0);
	REQUIRE(stats.addActor(kNpc, "ImperialRace"));
	REQUIRE(stats.setModifier(kNpc, kEnd, "Test", 50));

	const auto factor = skillUseFactor(stats, "OneHanded");

	REQUIRE(factor);
	CHECK(factor->value() == 1.0);
}

TEST_CASE("the stat factor is x3 at most, and the modifiers apply on top", "[skill_xp]")
{
	StatsService stats = serviceWithEnd(1000);

	CHECK(skillUseFactor(stats, "OneHanded")->value() == 3.0);

	REQUIRE(stats.setXpModifier("Professions", XpModifierKind::SkillXp, "OneHanded", 1.0));
	CHECK(skillUseFactor(stats, "OneHanded")->value() == 6.0);
}

TEST_CASE("a malus and a modifier of -100 % take the factor to 0", "[skill_xp]")
{
	CHECK(skillUseFactor(serviceWithEnd(-1000), "OneHanded")->value() == 0.0);

	StatsService stats = serviceWithEnd(50);
	REQUIRE(stats.setXpModifier("Professions", XpModifierKind::SkillXp, "OneHanded", -1.0));
	CHECK(skillUseFactor(stats, "OneHanded")->value() == 0.0);
}

TEST_CASE("without player stats there is no factor, whatever the modifiers", "[skill_xp]")
{
	StatsService stats = service();
	REQUIRE(stats.setXpModifier("Professions", XpModifierKind::SkillXp, "OneHanded", 0.2));

	CHECK_FALSE(skillUseFactor(stats, "OneHanded"));
}

TEST_CASE("the XP is multiplied by the factor", "[skill_xp]")
{
	CHECK(scaledSkillXp(63.0F, 2.0) == 126.0F);
	CHECK(scaledSkillXp(63.0F, 0.0) == 0.0F);
	// Exactly the game's XP at a factor of 1.
	CHECK(scaledSkillXp(83.16F, 1.0) == 83.16F);
	CHECK(scaledSkillXp(kMaxXp, 1.0) == kMaxXp);
}

TEST_CASE("a factor or a result that is not finite scales nothing", "[skill_xp]")
{
	CHECK(scaledSkillXp(63.0F, kInfinity) == std::nullopt);
	CHECK(scaledSkillXp(63.0F, kNaN) == std::nullopt);
	CHECK(scaledSkillXp(0.0F, kInfinity) == std::nullopt);
	CHECK(scaledSkillXp(kMaxXp, 2.0) == std::nullopt);
	CHECK(scaledSkillXp(std::numeric_limits<float>::quiet_NaN(), 1.0) == std::nullopt);
	// The learning bonus at its floor and modifiers that overflowed.
	CHECK(scaledSkillXp(63.0F, SkillUseFactor{ .learningBonus = -1.0, .modifiers = kInfinity }.value()) == std::nullopt);
}

TEST_CASE("a use is taken once inside its call", "[skill_xp][mark]")
{
	Mark mark;
	{
		const Mark::Scope use(mark, 1);
		CHECK(mark.take() == 1);
		// A whole level granted after the use's XP, still inside its call.
		CHECK(mark.take() == std::nullopt);
	}
	CHECK(mark.take() == std::nullopt);
}

TEST_CASE("a use whose XP is never computed leaves no mark", "[skill_xp][mark]")
{
	Mark mark;
	{
		const Mark::Scope use(mark, 1);
	}
	CHECK(mark.take() == std::nullopt);

	try {
		const Mark::Scope use(mark, 1);
		throw std::runtime_error("the call failed");
	} catch (const std::runtime_error&) {
		CHECK(mark.take() == std::nullopt);
	}
}

TEST_CASE("a use inside another one keeps the outer mark as it was", "[skill_xp][mark]")
{
	Mark              mark;
	const Mark::Scope outer(mark, 1);
	{
		const Mark::Scope inner(mark, 2);
		CHECK(mark.take() == 2);
	}
	// The outer XP is still to come.
	CHECK(mark.take() == 1);
	{
		const Mark::Scope inner(mark, 3);
	}
	// The outer mark was taken, and stays taken.
	CHECK(mark.take() == std::nullopt);
}

TEST_CASE("a call that is no use hides the use around it", "[skill_xp][mark]")
{
	Mark              mark;
	const Mark::Scope use(mark, 1);
	{
		const Mark::Scope grant(mark, std::nullopt);
		CHECK(mark.take() == std::nullopt);
	}
	CHECK(mark.take() == 1);
}
