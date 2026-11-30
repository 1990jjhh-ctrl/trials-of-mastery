#include "tom/stats/core/level_up_batch.h"

#include <utility>

namespace tom::stats
{

std::optional<std::vector<std::int32_t>> LevelUpBatch::add(std::int32_t level, bool anotherPending)
{
	levels_.push_back(level);
	if (anotherPending) {
		return std::nullopt;
	}
	return drop();
}

std::vector<std::int32_t> LevelUpBatch::drop()
{
	return std::exchange(levels_, {});
}

}
