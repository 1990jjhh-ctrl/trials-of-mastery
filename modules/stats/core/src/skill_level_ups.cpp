#include "tom/stats/core/skill_level_ups.h"

#include <cmath>
#include <cstddef>
#include <limits>

namespace tom::stats
{

std::optional<std::int32_t> skillLevel(double value)
{
	const double level = std::floor(value);
	// NaN fails both comparisons.
	if (!(level >= std::numeric_limits<std::int32_t>::min() && level <= std::numeric_limits<std::int32_t>::max())) {
		return std::nullopt;
	}
	return static_cast<std::int32_t>(level);
}

std::vector<std::int32_t> levelsAfter(std::int32_t before, std::int32_t now)
{
	if (now <= before) {
		return {};
	}
	std::vector<std::int32_t> levels;
	levels.reserve(static_cast<std::size_t>(static_cast<std::int64_t>(now) - before));
	// In 64 bits, so `level` does not overflow past a `now` of INT32_MAX.
	for (std::int64_t level = static_cast<std::int64_t>(before) + 1; level <= now; ++level) {
		levels.push_back(static_cast<std::int32_t>(level));
	}
	return levels;
}

}
