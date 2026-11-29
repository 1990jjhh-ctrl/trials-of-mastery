#include "Serialization.h"

#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/kept_record.h"
#include "tom/stats/core/persistence.h"
#include "tom/stats/core/stats_service.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <utility>

namespace tom::stats
{
namespace
{
// A four-character code as SKSE shows it in its log, e.g. 'TMST'.
constexpr std::uint32_t fourCharacterCode(const char (&code)[5])
{
	return (std::uint32_t{ static_cast<unsigned char>(code[0]) } << 24) |
	       (std::uint32_t{ static_cast<unsigned char>(code[1]) } << 16) |
	       (std::uint32_t{ static_cast<unsigned char>(code[2]) } << 8) | std::uint32_t{ static_cast<unsigned char>(code[3]) };
}

// The plugin's ID in the co-save and its one record, which holds the bytes of
// serialize(), with version kStatsRecordVersion.
constexpr std::uint32_t kUniqueId = fourCharacterCode("TMST");
constexpr std::uint32_t kStatsRecord = fourCharacterCode("STAT");

// Maps a saved FormID to the current one through SKSE, which knows the load
// order of the save and of this game. A FormID of a plugin that is no longer
// loaded does not resolve, so its actor is dropped.
class CoSaveActorIds final : public ActorIdResolver
{
public:
	explicit CoSaveActorIds(const SKSE::SerializationInterface& coSave) :
		coSave_(coSave) {}

	[[nodiscard]] std::optional<ActorId> resolve(ActorId saved) override
	{
		RE::FormID current = 0;
		if (!coSave_.ResolveFormID(saved, current)) {
			return std::nullopt;
		}
		return current;
	}

private:
	const SKSE::SerializationInterface& coSave_;
};

// The save's stats record while there is no service or while it comes from a
// newer build (kept_record.h).
KeptRecord g_keptRecord;

// The AvDeltas of the last restore, until kPostLoadGame applies them: in the
// load callback, the game may not have restored the actors' permanent
// modifiers yet. A revert drops them.
class RestoreDeltas
{
public:
	void set(AvDeltasByActor deltas)
	{
		const std::scoped_lock lock(mutex_);
		deltas_ = std::move(deltas);
	}

	[[nodiscard]] AvDeltasByActor take()
	{
		const std::scoped_lock lock(mutex_);
		return std::exchange(deltas_, {});
	}

private:
	std::mutex      mutex_;
	AvDeltasByActor deltas_;
};

RestoreDeltas g_restoreDeltas;

[[nodiscard]] bool hasService()
{
	return withService([](const StatsService& /*service*/) {});
}

[[nodiscard]] bool writeRecord(SKSE::SerializationInterface& coSave, std::uint32_t version, const Bytes& bytes)
{
	if (bytes.size() > (std::numeric_limits<std::uint32_t>::max)()) {
		SKSE::log::error("Co-save: {} bytes of stats do not fit in a record; the save holds no stats", bytes.size());
		return false;
	}
	const auto length = static_cast<std::uint32_t>(bytes.size());
	if (!coSave.OpenRecord(kStatsRecord, version) || !coSave.WriteRecordData(bytes.data(), length)) {
		SKSE::log::error("Co-save: the stats record could not be written");
		return false;
	}
	return true;
}

// The record the load kept goes back unchanged, instead of this session's
// stats.
void saveKeptRecord(SKSE::SerializationInterface& coSave, const SaveRecord& kept)
{
	if (!writeRecord(coSave, kept.version, kept.bytes)) {
		return;
	}
	if (const auto newer = newerThanThisBuild(kept)) {
		SKSE::log::warn("Co-save: {}; wrote it back unchanged ({} bytes), this session's stats are not saved", *newer,
			kept.bytes.size());
		return;
	}
	SKSE::log::info("Co-save: no service: wrote the kept STAT record back");
}

struct SavedStats
{
	Bytes       bytes;
	std::size_t actors = 0;
};

void save(SKSE::SerializationInterface& coSave)
{
	SKSE::log::info("Co-save: saving on thread {}", REX::W32::GetCurrentThreadId());
	if (const auto kept = g_keptRecord.current()) {
		saveKeptRecord(coSave, *kept);
		return;
	}
	const auto saved = withService([](const StatsService& service) {
		return SavedStats{ .bytes = serialize(service), .actors = service.actorIds().size() };
	});
	if (!saved) {
		SKSE::log::warn("Co-save: no stats service, so the save holds no stats");
		return;
	}
	const std::uint32_t version = testStatsRecordVersion();
	if (!writeRecord(coSave, version, saved->bytes)) {
		return;
	}
	SKSE::log::info("Co-save: wrote record STAT version {}, format version {}, {} actors, {} bytes", version,
		kSaveFormatVersion, saved->actors, saved->bytes.size());
}

void restoreRecord(const SKSE::SerializationInterface& coSave, const Bytes& bytes)
{
	// SKSE's FormID resolution is a game call, so it runs before the lock.
	CoSaveActorIds resolver{ coSave };
	auto           state = deserialize(bytes, resolver);
	if (!state) {
		SKSE::log::error("Co-save: record STAT version {} not read: {}; the save's stats are not restored",
			kStatsRecordVersion, state.error().message);
		return;
	}
	for (const auto& dropped : state->droppedActors) {
		SKSE::log::warn("Co-save: saved actor {:08X} dropped: {}", dropped.savedId, dropped.reason);
	}
	const auto actors = state->actors.size();
	const auto dropped = state->droppedActors.size();
	auto       result = withService([&](StatsService& service) { return restore(service, std::move(*state)); });
	if (!result) {
		SKSE::log::warn("Co-save: no stats service, so the save's stats are not restored");
		return;
	}
	SKSE::log::info("Co-save: read record STAT version {}, format version {}, {} actors restored, {} dropped",
		kStatsRecordVersion, kSaveFormatVersion, actors, dropped);
	for (const auto& error : result->errors) {
		SKSE::log::warn("Co-save: {}", error.message);
	}
	g_restoreDeltas.set(std::move(result->deltas));
}

// Reads the record's bytes; false, logged, if the record is shorter.
[[nodiscard]] bool readRecord(SKSE::SerializationInterface& coSave, Bytes& bytes)
{
	const auto length = static_cast<std::uint32_t>(bytes.size());
	if (coSave.ReadRecordData(bytes.data(), length) != length) {
		SKSE::log::error("Co-save: record STAT is shorter than its {} bytes; the save's stats are not restored", length);
		return false;
	}
	return true;
}

// Without a service, the record is kept unread for the next save.
void keepRecord(SKSE::SerializationInterface& coSave, std::uint32_t version, std::uint32_t length)
{
	Bytes bytes(length);
	if (!readRecord(coSave, bytes)) {
		return;
	}
	g_keptRecord.keep(SaveRecord{ .version = version, .bytes = std::move(bytes) });
	SKSE::log::warn("Co-save: no service: kept the STAT record ({} bytes) unread", length);
}

// With a service, the record is restored, or kept unread if it comes from a
// newer build.
void readStatsRecord(SKSE::SerializationInterface& coSave, std::uint32_t version, std::uint32_t length)
{
	Bytes bytes(length);
	if (!readRecord(coSave, bytes)) {
		return;
	}
	SaveRecord record{ .version = version, .bytes = std::move(bytes) };
	if (const auto newer = newerThanThisBuild(record)) {
		g_keptRecord.keep(std::move(record));
		SKSE::log::warn("Co-save: {}; kept unread, this session's stats are not saved", *newer);
		return;
	}
	if (version != kStatsRecordVersion) {
		SKSE::log::error(
			"Co-save: record STAT version {} is not supported, this build reads version {}; the "
			"save's stats are not restored",
			version, kStatsRecordVersion);
		return;
	}
	restoreRecord(coSave, record.bytes);
}

void load(SKSE::SerializationInterface& coSave)
{
	SKSE::log::info("Co-save: loading on thread {}", REX::W32::GetCurrentThreadId());
	const bool    service = hasService();
	std::uint32_t type = 0;
	std::uint32_t version = 0;
	std::uint32_t length = 0;
	while (coSave.GetNextRecordInfo(type, version, length)) {
		if (type != kStatsRecord) {
			SKSE::log::warn("Co-save: unknown record {:08X} version {} skipped", type, version);
			continue;
		}
		if (!service) {
			keepRecord(coSave, version, length);
			continue;
		}
		readStatsRecord(coSave, version, length);
	}
}

void revert(SKSE::SerializationInterface& /*coSave*/)
{
	SKSE::log::info("Co-save: revert on thread {}", REX::W32::GetCurrentThreadId());
	g_keptRecord.drop();
	(void)g_restoreDeltas.take();
	if (!withService([](StatsService& service) { service.resetSaveState(); })) {
		SKSE::log::warn("Co-save: no stats service to revert");
	}
}

// Nothing may escape into the game, which would end it.
template <void (*Callback)(SKSE::SerializationInterface&)>
void guarded(SKSE::SerializationInterface* coSave)
{
	try {
		Callback(*coSave);
	} catch (const std::exception& error) {
		SKSE::log::error("Co-save: {}", error.what());
	}
}
}

AvDeltasByActor takeRestoreDeltas()
{
	return g_restoreDeltas.take();
}

bool keepsStatsRecord()
{
	return g_keptRecord.holdsRecord();
}

void registerSerialization()
{
	const auto* coSave = SKSE::GetSerializationInterface();
	coSave->SetUniqueID(kUniqueId);
	coSave->SetSaveCallback(guarded<save>);
	coSave->SetLoadCallback(guarded<load>);
	coSave->SetRevertCallback(guarded<revert>);
}
}
