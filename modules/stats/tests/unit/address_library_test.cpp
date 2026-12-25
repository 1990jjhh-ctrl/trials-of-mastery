// Checking an Address Library file before the game library loads it (Stats
// plan, G6a).
#include "tom/stats/core/address_library.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using tom::stats::checkAddressLibrary;
using tom::stats::GameVersion;

namespace
{
using Bytes = std::vector<std::uint8_t>;

constexpr GameVersion kGame{ 1, 7, 104, 0 };

void add(Bytes& bytes, std::int32_t value)
{
	const auto at = bytes.size();
	bytes.resize(at + sizeof(value));
	std::memcpy(bytes.data() + at, &value, sizeof(value));
}

Bytes header(std::int32_t format, const GameVersion& version)
{
	Bytes bytes;
	add(bytes, format);
	for (const auto part : version) {
		add(bytes, part);
	}
	return bytes;
}

// Format 5 with `count` in the header and `offsets` 32-bit offsets.
Bytes dense(std::int32_t count, std::size_t offsets)
{
	auto bytes = header(5, kGame);
	bytes.resize(bytes.size() + 64);
	add(bytes, 8);
	add(bytes, 0);
	add(bytes, count);
	bytes.resize(bytes.size() + offsets * sizeof(std::uint32_t));
	return bytes;
}

// Format 2 with the name "Sky", `count` in the header and the entries.
Bytes sparse(std::int32_t count, const Bytes& entries, std::int32_t pointerSize = 8)
{
	auto bytes = header(2, kGame);
	add(bytes, 3);
	bytes.insert(bytes.end(), { 'S', 'k', 'y' });
	add(bytes, pointerSize);
	add(bytes, count);
	bytes.insert(bytes.end(), entries.begin(), entries.end());
	return bytes;
}

// The reason a file is refused, or "" for one that is accepted.
std::string reason(const Bytes& file)
{
	const auto result = checkAddressLibrary(file, kGame);
	return result ? "" : result.error();
}

// One entry with an 8-byte ID and an 8-byte offset (type 0x00), one that
// counts both up by one (0x11), one with a 4-byte ID and a 2-byte offset that
// counts in pointers (0xE7).
Bytes threeEntries()
{
	Bytes entries(17);
	entries.push_back(0x11);
	entries.push_back(0xE7);
	entries.resize(entries.size() + 6);
	return entries;
}
}

TEST_CASE("a whole Address Library file of the game's version is accepted", "[address_library]")
{
	CHECK(reason(dense(3, 3)).empty());
	CHECK(reason(sparse(3, threeEntries())).empty());
	auto first = sparse(3, threeEntries());
	first[0] = 1;
	CHECK(reason(first).empty());
}

TEST_CASE("a truncated Address Library file is refused at any length", "[address_library]")
{
	for (const auto& whole : { dense(3, 3), sparse(3, threeEntries()) }) {
		for (std::size_t length = 0; length < whole.size(); ++length) {
			const Bytes part(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length));
			CHECK(reason(part) == "the file is truncated");
		}
	}
}

TEST_CASE("an Address Library file of another format or version is refused", "[address_library]")
{
	CHECK(reason(header(3, kGame)) == "its format 3 is unknown");
	CHECK(reason(header(5, { 1, 6, 1170, 0 })) == "the file is for game version 1.6.1170.0, not 1.7.104.0");
}

TEST_CASE("an Address Library file with impossible counts is refused", "[address_library]")
{
	CHECK(reason(dense(0, 0)) == "its offset count is 0");
	CHECK(reason(dense(-1, 3)) == "its offset count is -1");
	CHECK(reason(sparse(0, {})) == "its address count is 0");
	CHECK(reason(sparse(1, { 0x11 }, 0)) == "its pointer size is 0");
}

TEST_CASE("an Address Library entry of an unknown type is refused", "[address_library]")
{
	CHECK(reason(sparse(2, { 0x11, 0x18 })) == "entry 1 has the unknown type 0x18");
}
