#include "tom/stats/core/kept_record.h"

#include "tom/stats/core/persistence.h"

#include <format>
#include <utility>

namespace tom::stats
{

std::optional<std::string> newerThanThisBuild(const SaveRecord& record)
{
	if (record.version > kStatsRecordVersion) {
		return std::format(
			"STAT record version {} is newer than this plugin ({})", record.version, kStatsRecordVersion);
	}
	// The bytes of another record version may be laid out differently.
	if (record.version != kStatsRecordVersion) {
		return std::nullopt;
	}
	const auto format = saveFormatVersion(record.bytes);
	if (!format || *format <= kSaveFormatVersion) {
		return std::nullopt;
	}
	return std::format("STAT record format version {} is newer than this plugin ({})", *format, kSaveFormatVersion);
}

void KeptRecord::keep(SaveRecord record)
{
	const std::scoped_lock lock(mutex_);
	record_ = std::move(record);
}

void KeptRecord::drop()
{
	const std::scoped_lock lock(mutex_);
	record_.reset();
}

std::optional<SaveRecord> KeptRecord::current() const
{
	const std::scoped_lock lock(mutex_);
	return record_;
}

bool KeptRecord::holdsRecord() const
{
	const std::scoped_lock lock(mutex_);
	return record_.has_value();
}

}
