// The record a session without a stats service keeps (Stats plan, G2).
#include "tom/stats/core/kept_record.h"

#include "stats_service_fixture.h"

#include "tom/stats/core/persistence.h"
#include "tom/stats/core/stats_service.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

using tom::stats::ActorIdResolver;
using tom::stats::Bytes;
using tom::stats::deserialize;
using tom::stats::KeptRecord;
using tom::stats::kSaveFormatVersion;
using tom::stats::kStatsRecordVersion;
using tom::stats::newerThanThisBuild;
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

// Counts the IDs it resolves.
class CountingIds final : public ActorIdResolver
{
public:
	std::optional<ActorId> resolve(ActorId saved) override
	{
		++resolved;
		return saved;
	}

	int resolved = 0;
};

// A saved player with stats, in the current format.
Bytes savedBytes()
{
	StatsService saved = service();
	REQUIRE(saved.addActor(kPlayer, "NordRace"));
	REQUIRE(saved.setBaseAdjustment(kPlayer, kCon, "Mod:Class", -1));
	return serialize(saved);
}

// The bytes with another format version in front.
Bytes withFormatVersion(Bytes bytes, std::uint32_t version)
{
	for (std::size_t i = 0; i < 4; ++i) {
		bytes[i] = static_cast<std::uint8_t>(version >> (8 * i));
	}
	return bytes;
}
}

TEST_CASE("nothing is kept at first", "[kept_record]")
{
	const KeptRecord kept;

	CHECK_FALSE(kept.current());
	CHECK_FALSE(kept.holdsRecord());
}

TEST_CASE("a kept record comes back unchanged with its version", "[kept_record]")
{
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = 7, .bytes = { 0x01, 0xFF, 0x00, 0x2A } });

	CHECK(kept.current() == SaveRecord{ .version = 7, .bytes = { 0x01, 0xFF, 0x00, 0x2A } });
	CHECK(kept.holdsRecord());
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
	CHECK_FALSE(kept.holdsRecord());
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

TEST_CASE("a record of this build is not newer", "[kept_record][newer]")
{
	CHECK(newerThanThisBuild(SaveRecord{ .version = kStatsRecordVersion, .bytes = savedBytes() }) == std::nullopt);
}

TEST_CASE("a newer record version is newer whatever its bytes", "[kept_record][newer]")
{
	const auto reason = newerThanThisBuild(SaveRecord{ .version = kStatsRecordVersion + 1, .bytes = { 0x01 } });

	CHECK(reason == std::string{ "STAT record version 2 is newer than this plugin (1)" });
	CHECK(newerThanThisBuild(SaveRecord{ .version = kStatsRecordVersion + 1, .bytes = {} }));
}

TEST_CASE("a newer format version in a record of this version is newer", "[kept_record][newer]")
{
	const auto reason = newerThanThisBuild(
		SaveRecord{ .version = kStatsRecordVersion, .bytes = withFormatVersion(savedBytes(), kSaveFormatVersion + 1) });

	CHECK(reason == std::string{ "STAT record format version 2 is newer than this plugin (1)" });
}

TEST_CASE("older and malformed records are not newer, so they are rejected as before", "[kept_record][newer]")
{
	// An older record version: its bytes may be laid out differently, so
	// their format version means nothing.
	CHECK_FALSE(newerThanThisBuild(SaveRecord{ .version = 0, .bytes = withFormatVersion(savedBytes(), 9) }));
	CHECK_FALSE(newerThanThisBuild(
		SaveRecord{ .version = kStatsRecordVersion, .bytes = withFormatVersion(savedBytes(), 0) }));
	// Too short to hold a format version.
	CHECK_FALSE(newerThanThisBuild(SaveRecord{ .version = kStatsRecordVersion, .bytes = { 0x02, 0x00 } }));
}

TEST_CASE("a newer format version is rejected before any actor is read", "[kept_record][newer]")
{
	// So a session that reads such a record anyway puts no part of it into
	// the service.
	CountingIds resolver;

	const auto state = deserialize(withFormatVersion(savedBytes(), kSaveFormatVersion + 1), resolver);

	CHECK_FALSE(state);
	CHECK(resolver.resolved == 0);
}
