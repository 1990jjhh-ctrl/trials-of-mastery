#include "tom/stats/core/kept_record.h"

#include <utility>

namespace tom::stats
{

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

}
