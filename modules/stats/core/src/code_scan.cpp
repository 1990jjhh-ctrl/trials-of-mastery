#include "tom/stats/core/code_scan.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>

namespace tom::stats
{
namespace
{
constexpr std::uint8_t kNearCallOpcode = 0xE8;
}

bool inRel32(std::uintptr_t from, std::uintptr_t to)
{
	const auto distance = static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from);
	return distance >= std::numeric_limits<std::int32_t>::min() && distance <= std::numeric_limits<std::int32_t>::max();
}

std::vector<std::size_t> findAll(std::span<const std::uint8_t> code, std::span<const std::uint8_t> pattern)
{
	std::vector<std::size_t> found;
	if (pattern.empty()) {
		return found;
	}
	for (std::size_t i = 0; i + pattern.size() <= code.size(); ++i) {
		if (std::ranges::equal(code.subspan(i, pattern.size()), pattern)) {
			found.push_back(i);
		}
	}
	return found;
}

std::expected<CodeCall, std::string> findCallAfter(std::span<const std::uint8_t> code, std::uintptr_t address,
	std::span<const std::uint8_t> prefix)
{
	const auto found = findAll(code, prefix);
	if (found.size() != 1) {
		return std::unexpected(std::format("the bytes before the call occur {} times, not once", found.size()));
	}
	const std::size_t offset = found.front() + prefix.size();
	if (code.size() - offset < kNearCallLength || code[offset] != kNearCallOpcode) {
		return std::unexpected(std::format("no call follows at + {:#x}", offset));
	}
	std::int32_t displacement = 0;
	std::memcpy(&displacement, code.data() + offset + 1, sizeof(displacement));
	// Unsigned arithmetic wraps, so a negative displacement goes back.
	return CodeCall{ .offset = offset,
		.target = address + offset + kNearCallLength + static_cast<std::uintptr_t>(std::intptr_t{ displacement }) };
}

}
