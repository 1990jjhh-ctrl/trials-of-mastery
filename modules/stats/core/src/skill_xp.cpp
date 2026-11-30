#include "tom/stats/core/skill_xp.h"

#include <cmath>
#include <limits>

namespace tom::stats
{

std::optional<SkillUseFactor> skillUseFactor(const StatsService& service, std::optional<std::string_view> skill)
{
	const auto bonus = service.learningBonus(service.player());
	if (!bonus) {
		return std::nullopt;
	}
	return SkillUseFactor{ .learningBonus = *bonus, .modifiers = skill ? service.skillXpFactor(*skill) : 1.0 };
}

std::optional<float> scaledSkillXp(float xp, double factor)
{
	const double scaled = xp * factor;
	// NaN fails the comparison; a double beyond the range of float must not
	// be converted. A factor that is not finite gives a result that is not,
	// also for 0 XP.
	if (!(std::abs(scaled) <= std::numeric_limits<float>::max())) {
		return std::nullopt;
	}
	return static_cast<float>(scaled);
}

}
