#include "AddressLibrary.h"

#include "HookSites.h"
#include "TestHooks.h"

#include "tom/stats/core/address_library.h"

#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <vector>

namespace tom::stats
{
std::expected<void, std::string> checkGameAddressLibrary()
{
	const auto    version = REL::Module::get().version();
	const auto    path = testAddressLibrary(std::format("Data/SKSE/Plugins/versionlib-{}.bin", version.string()));
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		return std::unexpected(std::format("{} cannot be opened", path.string()));
	}
	const std::vector<std::uint8_t> bytes{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
	if (file.bad()) {
		return std::unexpected(std::format("{} cannot be read", path.string()));
	}
	const auto usable = checkAddressLibrary(bytes, { version[0], version[1], version[2], version[3] });
	if (!usable) {
		return std::unexpected(std::format("{}: {}", path.string(), usable.error()));
	}
	return {};
}

std::expected<void, std::string> checkCharacterLookup()
{
	std::vector<REL::ID> ids{ library_ids::kPlayerGetSingleton, library_ids::kLookupActorValueByName };
	ids.insert(ids.end(), library_ids::kLookupById.begin(), library_ids::kLookupById.end());
	return AddressLookup().require(ids);
}
}
