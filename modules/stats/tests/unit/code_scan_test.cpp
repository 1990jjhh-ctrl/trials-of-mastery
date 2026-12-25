// Finding the machine code a hook patches (Stats plan, G4 to G6), and
// reading back what a hook wrote (G6a).
#include "tom/stats/core/code_scan.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using tom::stats::absoluteJumpTarget;
using tom::stats::CodeCall;
using tom::stats::findAll;
using tom::stats::findCallAfter;
using tom::stats::findCallsTo;
using tom::stats::indirectCallSlot;
using tom::stats::inRel32;
using tom::stats::nearCallTarget;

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

TEST_CASE("a near call at the start of the code gives its target", "[code_scan]")
{
	CHECK(nearCallTarget(Bytes{ 0xE8, 0x00, 0x01, 0x00, 0x00 }, kAddress) == kAddress + 5 + 0x100);
	CHECK(nearCallTarget(Bytes{ 0xE8, 0xFB, 0xFF, 0xFF, 0xFF, 0x90 }, kAddress) == kAddress);
	CHECK_FALSE(nearCallTarget(Bytes{ 0xE8, 0x00, 0x01, 0x00 }, kAddress));
	CHECK_FALSE(nearCallTarget(Bytes{ 0xE9, 0x00, 0x01, 0x00, 0x00 }, kAddress));
	CHECK_FALSE(nearCallTarget(Bytes{}, kAddress));
}

TEST_CASE("an indirect call at the start of the code gives its pointer's address", "[code_scan]")
{
	CHECK(indirectCallSlot(Bytes{ 0xFF, 0x15, 0x00, 0x01, 0x00, 0x00 }, kAddress) == kAddress + 6 + 0x100);
	CHECK(indirectCallSlot(Bytes{ 0xFF, 0x15, 0xF0, 0xFF, 0xFF, 0xFF }, kAddress) == kAddress - 10);
	CHECK_FALSE(indirectCallSlot(Bytes{ 0xFF, 0x15, 0x00, 0x01, 0x00 }, kAddress));
	CHECK_FALSE(indirectCallSlot(Bytes{ 0xFF, 0x25, 0x00, 0x01, 0x00, 0x00 }, kAddress));
}

TEST_CASE("an absolute jump gives the address after it", "[code_scan]")
{
	Bytes jump{ 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00, 0xF0, 0xDE, 0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12 };
	CHECK(absoluteJumpTarget(jump) == 0x123456789ABCDEF0);
	CHECK_FALSE(absoluteJumpTarget(Bytes(jump.begin(), jump.end() - 1)));
	// A jump through a pointer elsewhere.
	jump[2] = 0x08;
	CHECK_FALSE(absoluteJumpTarget(jump));
}

TEST_CASE("every near call to a target is found, and no other", "[code_scan]")
{
	// Calls at 0 and 10 to kAddress + 0x20, one at 5 to elsewhere, and one cut
	// off by the end of the code.
	const Bytes code{ 0xE8, 0x1B, 0, 0, 0, 0xE8, 0x1B, 0, 0, 0, 0xE8, 0x11, 0, 0, 0, 0xE8, 0x0C, 0, 0 };
	CHECK(findCallsTo(code, kAddress, kAddress + 0x20) == Offsets{ 0, 10 });
	CHECK(findCallsTo(code, kAddress, kAddress + 0x40).empty());
	CHECK(findCallsTo(Bytes{}, kAddress, kAddress).empty());
}
