#pragma once

// Finding the machine code a hook patches, in bytes that are only read
// (Stats plan, G4 to G7),
// and reading back what a hook wrote (G6a).

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tom::stats
{

// The length of a call instruction with a 32-bit displacement (E8 rel32).
inline constexpr std::size_t kNearCallLength = 5;
// The length of a call through a pointer with a 32-bit displacement
// (FF 15 rel32).
inline constexpr std::size_t kIndirectCallLength = 6;
// The length of a jump to the address in the 8 bytes after it
// (FF 25 00000000 addr64), as SKSE::Trampoline writes it for a near call.
inline constexpr std::size_t kAbsoluteJumpLength = 14;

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

// The same, for a call that must go to `target`: fails too when it goes
// elsewhere, as after another plugin redirected it.
[[nodiscard]] std::expected<CodeCall, std::string> findCallAfter(std::span<const std::uint8_t> code,
	std::uintptr_t address, std::span<const std::uint8_t> prefix, std::uintptr_t target);

// The target of the near call that code, loaded at `address`, starts with.
[[nodiscard]] std::optional<std::uintptr_t> nearCallTarget(std::span<const std::uint8_t> code, std::uintptr_t address);

// The address of the pointer that the indirect call at the start of code,
// which is loaded at `address`, goes through.
[[nodiscard]] std::optional<std::uintptr_t> indirectCallSlot(std::span<const std::uint8_t> code, std::uintptr_t address);

// The absolute jump to target.
[[nodiscard]] std::array<std::uint8_t, kAbsoluteJumpLength> absoluteJump(std::uintptr_t target);

// The target of the absolute jump that code starts with.
[[nodiscard]] std::optional<std::uintptr_t> absoluteJumpTarget(std::span<const std::uint8_t> code);

// The offset of every near call in code, which is loaded at `address`, that
// goes to target, in ascending order.
[[nodiscard]] std::vector<std::size_t> findCallsTo(std::span<const std::uint8_t> code, std::uintptr_t address,
	std::uintptr_t target);

}
