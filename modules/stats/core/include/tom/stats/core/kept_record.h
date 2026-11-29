#pragma once

// The co-save record a session keeps unread (Stats plan, G2; user decisions
// 2026-11-28): when the tables cannot be built, the save's stats record is
// kept unread at load and written back unchanged at each save, so a later
// session with working tables reads it again. A session with a service does
// the same with a record of a newer build (newerThanThisBuild). A revert, at
// a new game or before a load, drops it.
//
// The FormIDs in a record written back are those of the original save, as
// nothing resolves them. If the session that writes it back has another load
// order, a later session resolves an NPC's FormID against the wrong plugins
// and may drop the actor or give its stats to another one. The player's
// FormID, 0x14, is the same in every load order.

#include "tom/stats/core/persistence.h"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace tom::stats
{

// The version of the STAT record this build writes and reads. It says how
// the record is laid out; the bytes carry their own format version
// (kSaveFormatVersion).
inline constexpr std::uint32_t kStatsRecordVersion = 1;

// A co-save record as SKSE stores it: its version and its bytes.
struct SaveRecord
{
	std::uint32_t version = 0;
	Bytes         bytes;

	bool operator==(const SaveRecord&) const = default;
};

// Whether a STAT record comes from a newer build: its record version, or the
// format version its bytes start with, is newer than this build's. If so, the
// session keeps it unread and writes it back instead of its own stats, so a
// user who goes back to an older build loses nothing (user decision
// 2026-11-28). Returns the reason for the log, or nullopt for a record this
// build reads or rejects, e.g. an older or a malformed one.
[[nodiscard]] std::optional<std::string> newerThanThisBuild(const SaveRecord& record);

// Holds at most one record. Safe to call from any thread; it takes its own
// lock, never the service's, and calls nothing while it holds it.
class KeptRecord
{
public:
	// Keeps the record, replacing one kept before.
	void keep(SaveRecord record);

	// Drops the kept record, if any.
	void drop();

	// A copy of the kept record, or nullopt.
	[[nodiscard]] std::optional<SaveRecord> current() const;

	// Whether a record is kept, without copying it. While one is, the game
	// layer applies no AvDeltas (Stats plan, G3): this session's stats are
	// not saved, but the game's permanent modifiers are, so they have to
	// stay at the kept record's contributions.
	[[nodiscard]] bool holdsRecord() const;

private:
	mutable std::mutex        mutex_;
	std::optional<SaveRecord> record_;
};

}
