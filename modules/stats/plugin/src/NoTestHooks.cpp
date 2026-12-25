// The test hooks of TestHooks.h in a build without TOM_STATS_TEST_HOOKS: none.

#include "TestHooks.h"

#include "tom/stats/core/kept_record.h"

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

void testRegisterCsfCommands() {}
}
