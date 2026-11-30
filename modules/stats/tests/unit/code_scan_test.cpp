// Finding the machine code a hook patches (Stats plan, G6).
#include "tom/stats/core/code_scan.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using tom::stats::CodeCall;
using tom::stats::findAll;
using tom::stats::findCallAfter;
using tom::stats::inRel32;

namespace
{
using Bytes = std::vector<std::uint8_t>;
using Offsets = std::vector<std::size_t>;

constexpr std::uintptr_t kAddress = 0x140001000;
// mov ecx, 0x16
constexpr std::array<std::uint8_t, 5> kPrefix{ 0xB9, 0x16, 0x00, 0x00, 0x00 };
}

TEST_CASE("every occurrence of a pattern is found, overlapping ones too", "[code_scan]")
{
	CHECK(findAll(Bytes{ 1, 1, 1, 2, 1, 1 }, Bytes{ 1, 1 }) == Offsets{ 0, 1, 4 });
	CHECK(findAll(Bytes{ 1, 2 }, Bytes{ 1, 2 }) == Offsets{ 0 });
}

TEST_CASE("a pattern that is absent, empty or longer than the code is not found", "[code_scan]")
{
	CHECK(findAll(Bytes{ 1, 2, 3 }, Bytes{ 3, 2 }).empty());
	CHECK(findAll(Bytes{ 1, 2, 3 }, Bytes{}).empty());
	CHECK(findAll(Bytes{ 1 }, Bytes{ 1, 2 }).empty());
	CHECK(findAll(Bytes{}, Bytes{ 1 }).empty());
}

TEST_CASE("the call after a unique prefix is found with its target", "[code_scan]")
{
	const Bytes forward{ 0x90, 0xB9, 0x16, 0x00, 0x00, 0x00, 0xE8, 0x00, 0x01, 0x00, 0x00 };
	CHECK(findCallAfter(forward, kAddress, kPrefix) == CodeCall{ .offset = 6, .target = kAddress + 11 + 0x100 });

	// The skill XP routine's call of HandleEntryPoint on 1.7.104 goes back.
	const Bytes backward{ 0xB9, 0x16, 0x00, 0x00, 0x00, 0xE8, 0xE3, 0xF1, 0xBF, 0xFF };
	CHECK(findCallAfter(backward, 0x14078DE03, kPrefix) == CodeCall{ .offset = 5, .target = 0x14038CFF0 });
}

TEST_CASE("a prefix that is missing or not unique gives no call", "[code_scan]")
{
	CHECK_FALSE(findCallAfter(Bytes{ 0xE8, 0, 0, 0, 0 }, kAddress, kPrefix));
	CHECK_FALSE(findCallAfter(Bytes{ 0xB9, 0x16, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xB9, 0x16, 0, 0, 0 }, kAddress, kPrefix));
}

TEST_CASE("a prefix without a whole near call after it gives no call", "[code_scan]")
{
	// An indirect call, as another plugin may write it.
	CHECK_FALSE(findCallAfter(Bytes{ 0xB9, 0x16, 0, 0, 0, 0xFF, 0x15, 0, 0, 0, 0 }, kAddress, kPrefix));
	// The code ends inside the call, or right after the prefix.
	CHECK_FALSE(findCallAfter(Bytes{ 0xB9, 0x16, 0, 0, 0, 0xE8, 0, 0, 0 }, kAddress, kPrefix));
	CHECK_FALSE(findCallAfter(Bytes{ 0xB9, 0x16, 0, 0, 0 }, kAddress, kPrefix));
}

TEST_CASE("a 32-bit displacement reaches 2 GB up and down", "[code_scan]")
{
	CHECK(inRel32(kAddress, kAddress));
	CHECK(inRel32(kAddress, kAddress + 0x7FFFFFFF));
	CHECK_FALSE(inRel32(kAddress, kAddress + 0x80000000));
	CHECK(inRel32(kAddress, kAddress - 0x80000000));
	CHECK_FALSE(inRel32(kAddress, kAddress - 0x80000001));
}
