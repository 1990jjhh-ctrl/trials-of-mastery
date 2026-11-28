#pragma once

// The co-save record of a session without a stats service (Stats plan, G2;
// user decision 2026-11-28): when the tables cannot be built, the save's
// stats record is kept unread at load and written back unchanged at each
// save, so a later session with working tables reads it again. A revert, at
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

namespace tom::stats
{

// A co-save record as SKSE stores it: its version and its bytes.
struct SaveRecord
{
	std::uint32_t version = 0;
	Bytes         bytes;

	bool operator==(const SaveRecord&) const = default;
};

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

private:
	mutable std::mutex        mutex_;
	std::optional<SaveRecord> record_;
};

}
