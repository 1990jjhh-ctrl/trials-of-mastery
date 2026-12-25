#pragma once

// Finding the machine code a hook patches, in bytes that are only read
// (Stats plan, G4 and G6).

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace tom::stats
{

// The length of a call instruction with a 32-bit displacement (E8 rel32).
inline constexpr std::size_t kNearCallLength = 5;

// Whether a 32-bit displacement counted from `from`, the address after the
// instruction that holds it, reaches `to`.
[[nodiscard]] bool inRel32(std::uintptr_t from, std::uintptr_t to);

// A call instruction in scanned code.
struct CodeCall
{
	std::size_t    offset = 0;  // of the call instruction in the code
	std::uintptr_t target = 0;  // the address it calls

	bool operator==(const CodeCall&) const = default;
};

// The offset of every occurrence of pattern in code, in ascending order. None
// for an empty pattern.
[[nodiscard]] std::vector<std::size_t> findAll(std::span<const std::uint8_t> code, std::span<const std::uint8_t> pattern);

// The near call right after prefix in code, which is loaded at `address`.
// Fails, with the reason for the log, when prefix does not occur exactly once
// or no whole near call follows it.
[[nodiscard]] std::expected<CodeCall, std::string> findCallAfter(std::span<const std::uint8_t> code,
	std::uintptr_t address, std::span<const std::uint8_t> prefix);

}
