#include "tom/stats/core/code_scan.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <limits>

namespace tom::stats
{
namespace
{
constexpr std::array<std::uint8_t, 1> kNearCallOpcode{ 0xE8 };
constexpr std::array<std::uint8_t, 2> kIndirectCallOpcode{ 0xFF, 0x15 };
// jmp [rip + 0]
constexpr std::array<std::uint8_t, 6> kAbsoluteJump{ 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };

// What the instruction at the start of code, loaded at `address`, points to:
// opcode, then a 32-bit displacement from the address after both.
std::optional<std::uintptr_t> relativeTarget(std::span<const std::uint8_t> code, std::uintptr_t address,
	std::span<const std::uint8_t> opcode)
{
	std::int32_t      displacement = 0;
	const std::size_t length = opcode.size() + sizeof(displacement);
	if (code.size() < length || !std::ranges::equal(code.first(opcode.size()), opcode)) {
		return std::nullopt;
	}
	std::memcpy(&displacement, code.data() + opcode.size(), sizeof(displacement));
	// Unsigned arithmetic wraps, so a negative displacement goes back.
	return address + length + static_cast<std::uintptr_t>(std::intptr_t{ displacement });
}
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
	const auto        target = nearCallTarget(code.subspan(offset), address + offset);
	if (!target) {
		return std::unexpected(std::format("no call follows at + {:#x}", offset));
	}
	return CodeCall{ .offset = offset, .target = *target };
}

std::optional<std::uintptr_t> nearCallTarget(std::span<const std::uint8_t> code, std::uintptr_t address)
{
	return relativeTarget(code, address, kNearCallOpcode);
}

std::optional<std::uintptr_t> indirectCallSlot(std::span<const std::uint8_t> code, std::uintptr_t address)
{
	return relativeTarget(code, address, kIndirectCallOpcode);
}

std::optional<std::uintptr_t> absoluteJumpTarget(std::span<const std::uint8_t> code)
{
	if (code.size() < kAbsoluteJumpLength || !std::ranges::equal(code.first(kAbsoluteJump.size()), kAbsoluteJump)) {
		return std::nullopt;
	}
	std::uint64_t target = 0;
	std::memcpy(&target, code.data() + kAbsoluteJump.size(), sizeof(target));
	return static_cast<std::uintptr_t>(target);
}

std::vector<std::size_t> findCallsTo(std::span<const std::uint8_t> code, std::uintptr_t address, std::uintptr_t target)
{
	std::vector<std::size_t> found;
	for (std::size_t i = 0; i + kNearCallLength <= code.size(); ++i) {
		if (nearCallTarget(code.subspan(i), address + i) == target) {
			found.push_back(i);
		}
	}
	return found;
}

}
