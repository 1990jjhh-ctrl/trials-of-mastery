// The record a session without a stats service keeps (Stats plan, G2).
#include "tom/stats/core/kept_record.h"

#include "stats_service_fixture.h"

#include "tom/stats/core/persistence.h"
#include "tom/stats/core/stats_service.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>

using tom::stats::ActorIdResolver;
using tom::stats::deserialize;
using tom::stats::KeptRecord;
using tom::stats::SaveRecord;
using tom::stats::serialize;
using tom::stats::StatsService;

using namespace service_test;

namespace
{
class SameIds final : public ActorIdResolver
{
public:
	std::optional<ActorId> resolve(ActorId saved) override { return saved; }
};
}

TEST_CASE("nothing is kept at first", "[kept_record]")
{
	const KeptRecord kept;

	CHECK_FALSE(kept.current());
}

TEST_CASE("a kept record comes back unchanged with its version", "[kept_record]")
{
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = 7, .bytes = { 0x01, 0xFF, 0x00, 0x2A } });

	CHECK(kept.current() == SaveRecord{ .version = 7, .bytes = { 0x01, 0xFF, 0x00, 0x2A } });
	// A save reads it without using it up, so every save writes it back.
	CHECK(kept.current() == SaveRecord{ .version = 7, .bytes = { 0x01, 0xFF, 0x00, 0x2A } });
}

TEST_CASE("a later load's record replaces the kept one", "[kept_record]")
{
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = 1, .bytes = { 0x01 } });
	kept.keep(SaveRecord{ .version = 1, .bytes = { 0x02, 0x03 } });

	CHECK(kept.current() == SaveRecord{ .version = 1, .bytes = { 0x02, 0x03 } });
}

TEST_CASE("a revert drops the kept record", "[kept_record]")
{
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = 1, .bytes = { 0x01 } });

	kept.drop();

	CHECK_FALSE(kept.current());
	kept.drop();
	CHECK_FALSE(kept.current());
}

TEST_CASE("a record written back unchanged restores the saved stats later", "[kept_record]")
{
	StatsService saved = service();
	REQUIRE(saved.addActor(kPlayer, "NordRace"));
	REQUIRE(saved.setBaseAdjustment(kPlayer, kCon, "Mod:Class", -1));
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = 1, .bytes = serialize(saved) });

	// A session with working tables reads what the session without them
	// wrote back.
	SameIds    resolver;
	const auto state = deserialize(kept.current()->bytes, resolver);

	REQUIRE(state);
	CHECK(state->actors.at(kPlayer) == *saved.actorSnapshot(kPlayer));
}
