#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

namespace tom::stats
{
// Checks before a hook is written, so one that cannot be installed is only
// logged (D9). CommonLibSSE-NG shows a message box and ends the game instead:
// REL::ID::address() for an ID the Address Library does not have, and
// SKSE::Trampoline when it is full or out of reach of the patched call.

// What SKSE::Trampoline takes for each new target: a 14-byte jump for
// write_call<5>, an 8-byte pointer for write_call<6>.
inline constexpr std::size_t kNearCallJumpSize = 14;
inline constexpr std::size_t kIndirectCallPointerSize = 8;

// Finds Address Library IDs without ending the game for a missing one. It
// copies and sorts the whole library, so make one only while installing.
class AddressLookup
{
public:
	[[nodiscard]] std::optional<std::uintptr_t> find(REL::ID id) const;

private:
	// Only iterated: its operator() ends the game for an unknown offset.
	REL::Offset2ID ids_;
};

// Whether the trampoline has `size` free bytes and each call reaches all of
// them; `callEnds` are the addresses right after the calls. Fails with the
// reason for the log. Allocates nothing.
[[nodiscard]] std::expected<void, std::string> checkTrampoline(SKSE::Trampoline& trampoline, std::size_t size,
	std::span<const std::uintptr_t> callEnds);
}
