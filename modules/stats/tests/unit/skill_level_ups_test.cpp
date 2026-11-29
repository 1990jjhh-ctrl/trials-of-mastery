// The levels a skill level-up trains (Stats plan, G4).
#include "tom/stats/core/skill_level_ups.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using tom::stats::levelsAfter;
using tom::stats::SkillAdvanceCalls;
using tom::stats::skillLevel;

namespace
{
using Levels = std::vector<std::int32_t>;
using Calls = SkillAdvanceCalls<int>;

constexpr auto kMax = std::numeric_limits<std::int32_t>::max();
constexpr auto kMin = std::numeric_limits<std::int32_t>::min();
}

TEST_CASE("a skill level is the game's value rounded down", "[skill_level_ups]")
{
	CHECK(skillLevel(25.0) == 25);
	CHECK(skillLevel(25.999) == 25);
	CHECK(skillLevel(0.0) == 0);
	CHECK(skillLevel(-0.5) == -1);
	CHECK(skillLevel(103.0) == 103);
	CHECK(skillLevel(2147483647.0) == kMax);
	CHECK(skillLevel(-2147483648.0) == kMin);
}

TEST_CASE("a skill value that is no level gives none", "[skill_level_ups]")
{
	CHECK(skillLevel(std::numeric_limits<double>::quiet_NaN()) == std::nullopt);
	CHECK(skillLevel(std::numeric_limits<double>::infinity()) == std::nullopt);
	CHECK(skillLevel(-std::numeric_limits<double>::infinity()) == std::nullopt);
	CHECK(skillLevel(2147483648.0) == std::nullopt);
	CHECK(skillLevel(-2147483649.0) == std::nullopt);
}

TEST_CASE("the levels after the one before up to now are each level reached", "[skill_level_ups]")
{
	CHECK(levelsAfter(0, 3) == Levels{ 1, 2, 3 });
	CHECK(levelsAfter(50, 51) == Levels{ 51 });
	CHECK(levelsAfter(100, 103) == Levels{ 101, 102, 103 });
	CHECK(levelsAfter(kMax - 2, kMax) == Levels{ kMax - 1, kMax });
	CHECK(levelsAfter(kMin, kMin + 1) == Levels{ kMin + 1 });
}

TEST_CASE("no level is reached when the level did not rise", "[skill_level_ups]")
{
	CHECK(levelsAfter(5, 5).empty());
	CHECK(levelsAfter(6, 5).empty());
	CHECK(levelsAfter(kMax, kMax).empty());
}

TEST_CASE("an Advance call counts each level its skill reaches once", "[skill_level_ups]")
{
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 0).empty());

	CHECK(calls.reach("acrobatics", 3) == Levels{ 1, 2, 3 });
	CHECK(calls.reach("acrobatics", 3).empty());
	CHECK(calls.reach("acrobatics", 4) == Levels{ 4 });
	calls.end();

	CHECK(calls.empty());
}

TEST_CASE("a level reached outside an open Advance call of the skill is not counted", "[skill_level_ups]")
{
	Calls calls;
	CHECK(calls.reach("acrobatics", 3).empty());

	CHECK(calls.begin("acrobatics", 1, 50).empty());
	CHECK(calls.reach("smithing", 60).empty());
	CHECK(calls.innermost("smithing") == nullptr);
	calls.end();
	calls.end();

	CHECK(calls.reach("acrobatics", 51).empty());
}

TEST_CASE("a level set between two Advance calls is not counted", "[skill_level_ups]")
{
	// The console sets the level from 3 to 50 between the calls (ST-16).
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 0).empty());
	CHECK(calls.reach("acrobatics", 3) == Levels{ 1, 2, 3 });
	calls.end();

	CHECK(calls.begin("acrobatics", 1, 50).empty());
	CHECK(calls.reach("acrobatics", 51) == Levels{ 51 });
	calls.end();
}

TEST_CASE("a level that falls in a call is counted again only above the highest", "[skill_level_ups]")
{
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 10).empty());
	CHECK(calls.reach("acrobatics", 12) == Levels{ 11, 12 });
	CHECK(calls.reach("acrobatics", 8).empty());
	CHECK(calls.reach("acrobatics", 13) == Levels{ 13 });
	calls.end();
}

TEST_CASE("the innermost open call of a skill holds its source", "[skill_level_ups]")
{
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 0).empty());
	CHECK(calls.begin("smithing", 2, 5).empty());

	REQUIRE(calls.innermost("acrobatics") != nullptr);
	CHECK(calls.innermost("acrobatics")->source == 1);
	REQUIRE(calls.innermost("smithing") != nullptr);
	CHECK(calls.innermost("smithing")->source == 2);
	CHECK(calls.innermost("smithing")->counted == 5);
}

TEST_CASE("a call of a skill inside another one of the same skill counts no level twice", "[skill_level_ups]")
{
	// The outer call rises 3 -> 5 and, before its own event is counted, a
	// receiver starts an inner call that rises 5 -> 7.
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 3).empty());
	CHECK(calls.begin("acrobatics", 1, 5) == Levels{ 4, 5 });
	CHECK(calls.reach("acrobatics", 7) == Levels{ 6, 7 });
	calls.end();

	CHECK(calls.reach("acrobatics", 7).empty());
	CHECK(calls.reach("acrobatics", 8) == Levels{ 8 });
	calls.end();
	CHECK(calls.empty());
}

TEST_CASE("a call of another skill inside an open one keeps the skills apart", "[skill_level_ups]")
{
	Calls calls;
	CHECK(calls.begin("acrobatics", 1, 3).empty());
	CHECK(calls.begin("smithing", 2, 10).empty());
	CHECK(calls.reach("smithing", 11) == Levels{ 11 });
	CHECK(calls.reach("acrobatics", 4) == Levels{ 4 });
	calls.end();
	CHECK(calls.reach("smithing", 12).empty());
	calls.end();
}

TEST_CASE("ending a call when none is open does nothing", "[skill_level_ups]")
{
	Calls calls;
	calls.end();
	CHECK(calls.empty());
}
