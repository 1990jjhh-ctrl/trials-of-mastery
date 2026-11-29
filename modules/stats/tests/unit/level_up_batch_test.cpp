// The level-ups that share one stat box (Stats plan, G5).
#include "tom/stats/core/level_up_batch.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using tom::stats::LevelUpBatch;

namespace
{
using Levels = std::vector<std::int32_t>;
}

TEST_CASE("a single level-up completes its batch at once", "[level_up_batch]")
{
	LevelUpBatch batch;

	CHECK(batch.add(2, false) == Levels{ 2 });
	CHECK(batch.empty());
}

TEST_CASE("consecutive level-ups complete one batch after the last", "[level_up_batch]")
{
	LevelUpBatch batch;

	CHECK_FALSE(batch.add(2, true));
	CHECK_FALSE(batch.add(3, true));
	CHECK_FALSE(batch.empty());
	CHECK(batch.add(4, false) == Levels{ 2, 3, 4 });
	CHECK(batch.empty());

	SECTION("the next level-up starts a new batch")
	{
		CHECK(batch.add(5, false) == Levels{ 5 });
	}
}

TEST_CASE("dropping a batch returns its levels and starts a new one", "[level_up_batch]")
{
	LevelUpBatch batch;
	CHECK(batch.drop().empty());

	CHECK_FALSE(batch.add(7, true));
	CHECK_FALSE(batch.add(8, true));
	CHECK(batch.drop() == Levels{ 7, 8 });
	CHECK(batch.empty());

	CHECK(batch.add(9, false) == Levels{ 9 });
}
