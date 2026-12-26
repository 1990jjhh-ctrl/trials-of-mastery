#include "HookSites.h"

#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <vector>

namespace tom::stats
{
static_assert(kNearCallJumpSize == kAbsoluteJumpLength);
static_assert(kStubSize == sizeof(MoveToR9) + kAbsoluteJumpLength);

namespace
{
// MEM_FREE, MEM_COMMIT, MEM_RESERVE and PAGE_EXECUTE_READWRITE, whose names
// windows.h takes as macros.
constexpr std::uint32_t kMemFree = 0x10000;
constexpr std::uint32_t kMemCommit = 0x1000;
constexpr std::uint32_t kMemReserve = 0x2000;
constexpr std::uint32_t kPageExecuteReadWrite = 0x40;

// Commits `size` bytes at the first address from `at` on, rounded up to
// `granularity`, if the region holds them and the address is at most `last`.
void* allocateIn(const REX::W32::MEMORY_BASIC_INFORMATION& region, std::uintptr_t at, std::size_t size,
	std::uintptr_t last, std::uintptr_t granularity)
{
	const auto regionBase = reinterpret_cast<std::uintptr_t>(region.baseAddress);
	const auto regionEnd = regionBase + region.regionSize;
	const auto candidate = ((std::max)(regionBase, at) + granularity - 1) / granularity * granularity;
	if (region.state != kMemFree || candidate + size > regionEnd || candidate > last) {
		return nullptr;
	}
	return REX::W32::VirtualAlloc(reinterpret_cast<void*>(candidate), size, kMemCommit | kMemReserve,
		kPageExecuteReadWrite);
}

// Free memory of `size` bytes within 2 GB above or below `address`, or
// nullptr. SKSE::Trampoline::create() does the same search, but shows a
// message box and ends the game when it fails, which D9 rules out.
void* allocateNear(std::uintptr_t address, std::size_t size)
{
	constexpr std::uintptr_t kRange = std::uintptr_t{ 1 } << 31;
	REX::W32::SYSTEM_INFO    system{};
	REX::W32::GetSystemInfo(&system);
	const std::uintptr_t granularity = system.allocationGranularity;
	std::uintptr_t       at = address > kRange ? address - kRange : 0;
	const std::uintptr_t last = address + kRange - size;
	while (at < last) {
		REX::W32::MEMORY_BASIC_INFORMATION region{};
		if (REX::W32::VirtualQuery(reinterpret_cast<const void*>(at), &region, sizeof(region)) == 0) {
			return nullptr;
		}
		if (void* memory = allocateIn(region, at, size, last, granularity)) {
			return memory;
		}
		at = reinterpret_cast<std::uintptr_t>(region.baseAddress) + region.regionSize;
	}
	return nullptr;
}
}

std::optional<std::uintptr_t> AddressLookup::find(REL::ID id) const
{
	const auto found = std::ranges::find(ids_.begin(), ids_.end(), id.id(), &REL::Offset2ID::value_type::id);
	if (found == ids_.end() || found->offset == 0 || testMissesId(id.id())) {
		return std::nullopt;
	}
	return REL::Module::get().base() + static_cast<std::uintptr_t>(found->offset);
}

std::expected<void, std::string> AddressLookup::require(std::span<const REL::ID> ids) const
{
	std::string missing;
	for (const auto id : ids) {
		if (!find(id)) {
			missing += std::format("{}{}", missing.empty() ? "" : ", ", id.id());
		}
	}
	if (!missing.empty()) {
		return std::unexpected(std::format("the Address Library has no ID {}", missing));
	}
	return {};
}

std::expected<void, std::string> AddressLookup::requireWithSink(std::span<const REL::ID> ids) const
{
	std::vector<REL::ID> all(ids.begin(), ids.end());
	all.insert(all.end(), library_ids::kAddEventSink.begin(), library_ids::kAddEventSink.end());
	return require(all);
}

std::span<const std::uint8_t> codeAt(std::uintptr_t begin, std::size_t length)
{
	return { reinterpret_cast<const std::uint8_t*>(begin), length };
}

std::expected<std::uintptr_t, std::string> createTrampoline(SKSE::Trampoline& trampoline, std::string_view module,
	std::uintptr_t moduleEnd, std::size_t size)
{
	const auto  asked = testTrampolineMemory(module, { .moduleEnd = moduleEnd, .size = size });
	void* const memory = asked ? allocateNear(asked->moduleEnd, asked->size) : nullptr;
	if (memory == nullptr) {
		return std::unexpected(std::format("no memory for a trampoline within reach of {}", module));
	}
	trampoline.set_trampoline(memory, asked->size);
	return reinterpret_cast<std::uintptr_t>(memory);
}

std::expected<void, std::string> checkTrampoline(SKSE::Trampoline& trampoline, std::size_t size,
	std::span<const std::uintptr_t> callEnds)
{
	if (trampoline.free_size() < size) {
		return std::unexpected(
			std::format("the trampoline has {} free bytes, not the {} needed", trampoline.free_size(), size));
	}
	// Allocating no bytes takes none and gives the address of the next ones.
	const auto next = reinterpret_cast<std::uintptr_t>(trampoline.allocate(0));
	for (const auto end : callEnds) {
		if (!inRel32(end, next) || !inRel32(end, next + size)) {
			return std::unexpected(
				std::format("the trampoline at {:#x} is out of reach of the call that ends at {:#x}", next, end));
		}
	}
	return {};
}

std::uintptr_t writeStub(SKSE::Trampoline& trampoline, const MoveToR9& move, std::uintptr_t target)
{
	auto* const stub = static_cast<std::uint8_t*>(trampoline.allocate(kStubSize));
	std::ranges::copy(absoluteJump(target), std::ranges::copy(move, stub).out);
	return reinterpret_cast<std::uintptr_t>(stub);
}

bool writeNearCall(SKSE::Trampoline& trampoline, std::uintptr_t call, std::uintptr_t target)
{
	if (!testFailsWrite(call)) {
		trampoline.write_call<kNearCallLength>(call, target);
	}
	const auto jump = nearCallTarget(codeAt(call, kNearCallLength), call);
	return jump && absoluteJumpTarget(codeAt(*jump, kAbsoluteJumpLength)) == target;
}

bool writeIndirectCall(SKSE::Trampoline& trampoline, std::uintptr_t call, std::uintptr_t target)
{
	if (!testFailsWrite(call)) {
		trampoline.write_call<kIndirectCallLength>(call, target);
	}
	const auto slot = indirectCallSlot(codeAt(call, kIndirectCallLength), call);
	if (!slot) {
		return false;
	}
	return readSlot(*slot) == target;
}

bool writeSlot(std::uintptr_t slot, std::uintptr_t target)
{
	if (!testFailsWrite(slot)) {
		REL::Relocation<std::uintptr_t>{ slot }.write_vfunc(0, target);
	}
	return readSlot(slot) == target;
}

std::uintptr_t readSlot(std::uintptr_t slot)
{
	std::uintptr_t held = 0;
	std::memcpy(&held, reinterpret_cast<const void*>(slot), sizeof(held));
	return held;
}
}
