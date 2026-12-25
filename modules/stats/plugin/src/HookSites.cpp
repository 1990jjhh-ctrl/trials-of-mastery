#include "HookSites.h"

#include "tom/stats/core/code_scan.h"

#include <algorithm>
#include <format>

namespace tom::stats
{
std::optional<std::uintptr_t> AddressLookup::find(REL::ID id) const
{
	const auto found = std::ranges::find(ids_.begin(), ids_.end(), id.id(), &REL::Offset2ID::value_type::id);
	if (found == ids_.end() || found->offset == 0) {
		return std::nullopt;
	}
	return REL::Module::get().base() + static_cast<std::uintptr_t>(found->offset);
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
}
