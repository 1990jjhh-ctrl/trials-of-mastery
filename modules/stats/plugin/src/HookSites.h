#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace tom::stats
{
// Installing a hook so that one that cannot be installed is only logged (D9;
// Stats plan, G6a). CommonLibSSE-NG shows a message box and ends the game
// instead: REL::ID::address() for an ID the Address Library does not have, and
// SKSE::Trampoline when it gets no memory, is full or is out of reach of the
// patched call. And it does not tell when a write failed.
//
// A set of hooks can fail after some of its calls are written. Nothing is put
// back then, since that write could fail too. Each replacement does just what
// the call it replaced did until its whole set is written, so a part of a set
// changes nothing.

// What SKSE::Trampoline takes for each new target: a 14-byte jump for
// write_call<5>, an 8-byte pointer for write_call<6>.
inline constexpr std::size_t kNearCallJumpSize = 14;
inline constexpr std::size_t kIndirectCallPointerSize = 8;

// The code of an instruction that copies a register the hooked function keeps
// into r9, the fourth argument of the call that follows.
using MoveToR9 = std::array<std::uint8_t, 3>;
// What writeStub() takes: the move and a 14-byte jump.
inline constexpr std::size_t kStubSize = sizeof(MoveToR9) + 14;

// Address Library IDs (AE) that CommonLibSSE-NG looks up inside its own
// functions, named after them. What uses one checks its IDs first.
namespace library_ids
{
inline constexpr REL::ID kDataHandlerGetSingleton{ 400269 };
inline constexpr REL::ID kScriptEventSourceHolderGetSingleton{ 14298 };
inline constexpr REL::ID kUiGetSingleton{ 400327 };
inline constexpr REL::ID kPlayerGetSingleton{ 403521 };
inline constexpr REL::ID kActorGetLevel{ 37334 };
inline constexpr REL::ID kLookupActorValueByName{ 27203 };
inline constexpr REL::ID kGetActorValueModifier{ 38469 };
inline constexpr REL::ID kSkillIncreaseGetEventSource{ 40320 };
inline constexpr REL::ID kLevelIncreaseGetEventSource{ 40319 };
// BSTEventSource::AddEventSink() grows an array through the MemoryManager's
// GetSingleton(), Allocate() and Deallocate().
inline constexpr std::array kAddEventSink{ REL::ID{ 11141 }, REL::ID{ 68115 }, REL::ID{ 68117 } };
// TESForm::LookupByID(): the map of all forms, its lock, and that lock's
// LockForRead() and UnlockForRead().
inline constexpr std::array kLookupById{ REL::ID{ 400507 }, REL::ID{ 400517 }, REL::ID{ 68233 }, REL::ID{ 68239 } };
}

// Finds Address Library IDs without ending the game for a missing one. It
// copies and sorts the whole library, so make one only while installing.
class AddressLookup
{
public:
	[[nodiscard]] std::optional<std::uintptr_t> find(REL::ID id) const;

	// Whether the library has every one of the IDs. Fails with the reason for
	// the log, which names the missing ones.
	[[nodiscard]] std::expected<void, std::string> require(std::span<const REL::ID> ids) const;
	// The same, for code that also registers an event sink.
	[[nodiscard]] std::expected<void, std::string> requireWithSink(std::span<const REL::ID> ids) const;

private:
	// Only iterated: its operator() ends the game for an unknown offset.
	REL::Offset2ID ids_;
};

// Machine code in memory, which must be readable.
[[nodiscard]] std::span<const std::uint8_t> codeAt(std::uintptr_t begin, std::size_t length);

// Gives the trampoline `size` bytes of memory of its own within 2 GB of
// `moduleEnd`, the end of the code to hook, and returns their address. Fails
// with the reason for the log; the trampoline then stays empty. The memory is
// never released: the hooks jump through it until the game ends.
//
// SKSE's branch pool is not used: without enough room, SKSE 2.3.1 ends the
// call with a write to address 0 (its assertion), and CommonLibSSE-NG's
// Trampoline::create() ends the game.
[[nodiscard]] std::expected<std::uintptr_t, std::string> createTrampoline(SKSE::Trampoline& trampoline,
	std::string_view module, std::uintptr_t moduleEnd, std::size_t size);

// Whether the trampoline has `size` free bytes and each call reaches all of
// them; `callEnds` are the addresses right after the calls. Fails with the
// reason for the log. Allocates nothing.
[[nodiscard]] std::expected<void, std::string> checkTrampoline(SKSE::Trampoline& trampoline, std::size_t size,
	std::span<const std::uintptr_t> callEnds);

// Writes a stub into the trampoline and returns its address: `move`, then a
// jump to `target`. A call replaced with a call of the stub passes `target` a
// register that the call itself does not. checkTrampoline() must have passed
// for a size that includes kStubSize.
[[nodiscard]] std::uintptr_t writeStub(SKSE::Trampoline& trampoline, const MoveToR9& move, std::uintptr_t target);

// Replaces the near call (E8 rel32), or the call through a pointer (FF 15
// rel32), at `call` with a call of `target`; checkTrampoline() must have
// passed. Returns whether the call goes to `target` now. If not, the code
// could not be made writable, and the call is as it was.
[[nodiscard]] bool writeNearCall(SKSE::Trampoline& trampoline, std::uintptr_t call, std::uintptr_t target);
[[nodiscard]] bool writeIndirectCall(SKSE::Trampoline& trampoline, std::uintptr_t call, std::uintptr_t target);

// Replaces the function pointer at `slot`, an entry of a virtual table, with
// `target`. Returns whether the slot holds `target` now; if not, it is as it
// was.
[[nodiscard]] bool writeSlot(std::uintptr_t slot, std::uintptr_t target);

// The function pointer that the slot holds.
[[nodiscard]] std::uintptr_t readSlot(std::uintptr_t slot);
}
