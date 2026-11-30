#include "CsfSkills.h"

#include "HookSites.h"
#include "Service.h"
#include "SkillTraining.h"
#include "SkillXp.h"
#include "TestHooks.h"

#include "tom/stats/core/code_scan.h"
#include "tom/stats/core/csf_skills.h"
#include "tom/stats/core/skill_level_ups.h"
#include "tom/stats/core/skill_xp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tom::stats
{
namespace
{
// --- CSF 3.2.0 ----------------------------------------------------------------
//
// From CSF's MIT source (tag v3.2.0) and a disassembly of its CustomSkills.dll
// with the PDB (Stats plan, S7 result). RVAs are of that build.

constexpr const wchar_t* kCsfModule = L"CustomSkills.dll";
constexpr const char*    kCsfSender = "CustomSkills";

// Relative to the game folder, the game's working directory: where CSF 3.2.0
// reads its skill configs.
constexpr std::string_view kCsfConfigFolder = "Data/SKSE/Plugins/CustomSkills";

// The interface and its event, as CSF's public headers define them
// (include/CustomSkills/Stubs.h and Events.h): message type 0 carries a
// pointer to the interface, and dispatcher 0 is the event source of the
// skill increase event.
constexpr std::uint32_t kCsfInterfaceMessage = 0;
constexpr std::uint32_t kCsfSkillIncreaseDispatcher = 0;
constexpr std::uint32_t kCsfInterfaceVersion = 1;

struct CsfInterface
{
	std::uint32_t interfaceVersion;
	void (*showStatsMenu)(const char* skillId);
	void (*advanceSkill)(const char* skillId, float magnitude);
	void (*incrementSkill)(const char* skillId, std::uint32_t count);
	void* (*getEventDispatcher)(std::uint32_t dispatcherId);
};
static_assert(sizeof(CsfInterface) == 0x28);

struct CsfSkillIncreaseEvent
{
	const char* skillId;
};
static_assert(sizeof(CsfSkillIncreaseEvent) == 0x8);

// BGSEntryPoint::HandleEntryPoint (AE). Advance calls it through CSF's own
// pointer, which is how the scan finds Advance.
constexpr REL::ID kHandleEntryPoint{ 23526 };

constexpr auto kModSkillUse = static_cast<std::uint8_t>(RE::BGSEntryPoint::ENTRY_POINT::kModSkillUse);
// mov ecx, 0x16 (Mod Skill Use); call [rip + disp32]: Advance's perk entry
// call. Unique in 3.2.0.
constexpr std::array<std::uint8_t, 7> kPerkEntryCall{ 0xB9, kModSkillUse, 0x00, 0x00, 0x00, 0xFF, 0x15 };
constexpr std::size_t                 kMoveEcxLength = 5;
constexpr std::size_t                 kIndirectCallLength = 6;
// mov rax, [r14 + 0x40], right after the perk entry call: Advance loads the
// level global from where 3.2.0's Skill holds it.
constexpr std::array<std::uint8_t, 4> kLoadLevelGlobal{ 0x49, 0x8B, 0x46, 0x40 };
constexpr std::size_t                 kLevelLoadScanLength = 0x20;
// mov r14, rcx: Advance keeps its Skill in r14, and the load above shows that
// it still does at the perk entry call. Once before that call in 3.2.0.
constexpr std::array<std::uint8_t, 3> kMoveSkillToR14{ 0x4C, 0x8B, 0xF1 };
// What a caller of Advance does to its isSkillUse argument within the 0x20
// bytes before the call: mov r9b, 1, or xor r9d, r9d.
constexpr std::array<std::uint8_t, 3> kSetIsUse{ 0x41, 0xB1, 0x01 };
constexpr std::array<std::uint8_t, 3> kClearIsUse{ 0x45, 0x33, 0xC9 };
constexpr std::size_t                 kCallerLookBack = 0x20;

constexpr std::uint32_t kAdvanceRva = 0x4CAE0;
constexpr std::uint32_t kPerkEntryOffset = 0x15B;

struct Caller
{
	std::uint32_t    rva;  // of the call instruction
	bool             isUse;
	std::string_view name;
};

// The five direct calls of Advance, in RVA order.
constexpr std::array kAdvanceCallers{
	Caller{ 0x15394, true, "the interface's AdvanceSkill" },
	Caller{ 0x30E41, true, "UseWorkbench" },
	Caller{ 0x319F3, true, "SkillUse::UseSkill" },
	Caller{ 0x4D35B, false, "Skill::Increment (trainers, books, IncrementSkill)" },
	Caller{ 0x4EC0A, true, "Papyrus AdvanceSkill" },
};

// The members of 3.2.0's Skill that G4 and G6 read: its ID, an MSVC
// std::string, and its level global.
constexpr std::size_t kSkillIdOffset = 0x00;
constexpr std::size_t kSkillLevelOffset = 0x40;
// An MSVC std::string holds up to 15 characters in place, else a pointer at
// +0; its size is at +0x10, its capacity at +0x18.
constexpr std::size_t kStringSizeOffset = 0x10;
constexpr std::size_t kStringCapacityOffset = 0x18;
constexpr std::size_t kStringInPlaceCapacity = 15;
// Longer than any skill ID; a longer size means the layout is not the one
// read here.
constexpr std::size_t kMaxSkillIdLength = 0x100;

// The stub of the perk entry hook, which CSF's call reaches in place of
// HandleEntryPoint: mov r9, r14; jmp [rip + 0]; dq csfPerkEntryCall. It passes
// the Skill as the fourth argument and leaves everything else to the function
// it jumps to: the first three arguments, and the stack with CSF's return
// address, alignment and shadow space as the call left it. r9 is volatile, and
// HandleEntryPoint takes no fourth argument for Mod Skill Use; r14, which is
// not volatile, is only read.
constexpr std::array<std::uint8_t, 9> kPerkEntryStub{ 0x4D, 0x8B, 0xCE, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
constexpr std::size_t                 kPerkEntryStubSize = kPerkEntryStub.size() + sizeof(std::uintptr_t);

// Holds what SKSE::Trampoline writes for the hooks: the one 14-byte jump that
// the five Advance calls share, the stub, and the 8-byte pointer to the stub
// for the perk entry call. SKSE's trampoline may be out of rel32 reach of
// CustomSkills.dll.
constexpr std::size_t kCsfTrampolineSize = kNearCallJumpSize + kPerkEntryStubSize + kIndirectCallPointerSize;

constexpr std::uint8_t kCallOpcode = 0xE8;
constexpr std::size_t  kCallLength = 5;

// --- Reading CustomSkills.dll ----------------------------------------------------

// IMAGE_SCN_MEM_EXECUTE and IMAGE_DIRECTORY_ENTRY_EXCEPTION, whose names
// windows.h takes as macros.
constexpr std::uint32_t kExecutableSection = 0x20000000;
constexpr std::size_t   kExceptionDirectory = 3;

struct RuntimeFunction
{
	std::uint32_t begin;
	std::uint32_t end;
	std::uint32_t unwindInfo;
};
static_assert(sizeof(RuntimeFunction) == 0xC);

struct CodeRange
{
	std::uintptr_t begin;
	std::size_t    size;
};

// A loaded DLL's executable sections and its function table (.pdata).
struct ModuleImage
{
	std::uintptr_t                   base = 0;
	std::size_t                      size = 0;
	std::vector<CodeRange>           code;
	std::span<const RuntimeFunction> functions;
};

std::optional<ModuleImage> moduleImage(const wchar_t* name)
{
	const auto handle = REX::W32::GetModuleHandleW(name);
	if (handle == nullptr) {
		return std::nullopt;
	}
	const auto  base = reinterpret_cast<std::uintptr_t>(handle);
	const auto* dos = reinterpret_cast<const REX::W32::IMAGE_DOS_HEADER*>(base);
	const auto* nt = reinterpret_cast<const REX::W32::IMAGE_NT_HEADERS64*>(base + dos->lfanew);
	ModuleImage image{ .base = base, .size = nt->optionalHeader.imageSize, .code = {}, .functions = {} };
	// The section headers follow the optional header.
	const auto* first = reinterpret_cast<const REX::W32::IMAGE_SECTION_HEADER*>(
		reinterpret_cast<const std::byte*>(&nt->optionalHeader) + nt->fileHeader.optionalHeaderSize);
	for (const auto& section : std::span{ first, nt->fileHeader.sectionCount }) {
		if ((section.characteristics & kExecutableSection) != 0) {
			image.code.push_back({ base + section.virtualAddress, section.virtualSize });
		}
	}
	const auto& exceptions = nt->optionalHeader.dataDirectory[kExceptionDirectory];
	image.functions = { reinterpret_cast<const RuntimeFunction*>(base + exceptions.virtualAddress),
		exceptions.size / sizeof(RuntimeFunction) };
	return image;
}

std::span<const std::uint8_t> codeAt(std::uintptr_t begin, std::size_t length)
{
	return { reinterpret_cast<const std::uint8_t*>(begin), length };
}

bool contains(std::span<const std::uint8_t> code, std::span<const std::uint8_t> pattern)
{
	return !findAll(code, pattern).empty();
}

std::optional<RuntimeFunction> functionAt(const ModuleImage& image, std::uintptr_t address)
{
	const auto rva = address - image.base;
	for (const auto& function : image.functions) {
		if (rva >= function.begin && rva < function.end) {
			return function;
		}
	}
	return std::nullopt;
}

std::uintptr_t callTarget(std::uintptr_t at)
{
	std::int32_t displacement = 0;
	std::memcpy(&displacement, reinterpret_cast<const void*>(at + 1), sizeof(displacement));
	return at + kCallLength + static_cast<std::intptr_t>(displacement);
}

void addCallsTo(const CodeRange& range, std::uintptr_t target, std::vector<std::uintptr_t>& calls)
{
	for (auto at = range.begin; at + kCallLength <= range.begin + range.size; ++at) {
		if (*reinterpret_cast<const std::uint8_t*>(at) == kCallOpcode && callTarget(at) == target) {
			calls.push_back(at);
		}
	}
}

// Every E8 call to target in the DLL's code.
std::vector<std::uintptr_t> findCallsTo(const ModuleImage& image, std::uintptr_t target)
{
	std::vector<std::uintptr_t> calls;
	for (const auto& range : image.code) {
		addCallsTo(range, target, calls);
	}
	return calls;
}

// The address of the pointer that the call [rip + disp32] at `call` goes
// through.
std::uintptr_t callSlot(std::uintptr_t call)
{
	std::int32_t displacement = 0;
	std::memcpy(&displacement, reinterpret_cast<const void*>(call + 2), sizeof(displacement));
	return call + kIndirectCallLength + static_cast<std::intptr_t>(displacement);
}

// Whether the call [rip + disp32] at `call` goes through a pointer in the DLL
// that holds HandleEntryPoint.
bool callsHandleEntryPoint(const ModuleImage& image, std::uintptr_t call)
{
	const auto     slot = callSlot(call);
	std::uintptr_t pointer = 0;
	if (slot < image.base || slot + sizeof(pointer) > image.base + image.size) {
		return false;
	}
	std::memcpy(&pointer, reinterpret_cast<const void*>(slot), sizeof(pointer));
	return pointer == kHandleEntryPoint.address();
}

void addPerkEntryCalls(const ModuleImage& image, const CodeRange& range, std::vector<std::uintptr_t>& calls)
{
	for (const auto at : findAll(codeAt(range.begin, range.size), kPerkEntryCall)) {
		const auto call = range.begin + at + kMoveEcxLength;
		if (callsHandleEntryPoint(image, call)) {
			calls.push_back(call);
		}
	}
}

// Advance's Mod Skill Use calls of HandleEntryPoint.
std::vector<std::uintptr_t> findPerkEntryCalls(const ModuleImage& image)
{
	std::vector<std::uintptr_t> calls;
	for (const auto& range : image.code) {
		addPerkEntryCalls(image, range, calls);
	}
	return calls;
}

// Whether the caller at `call` passes isSkillUse true, false, or neither
// clearly.
std::optional<bool> passesIsUse(std::uintptr_t call)
{
	const auto before = codeAt(call - kCallerLookBack, kCallerLookBack);
	const bool sets = contains(before, kSetIsUse);
	const bool clears = contains(before, kClearIsUse);
	if (sets == clears) {
		return std::nullopt;
	}
	return sets;
}

std::string_view kindText(bool isUse)
{
	return isUse ? "a use" : "a grant";
}

// Finds Advance and its callers where CSF 3.2.0 has them, or logs what
// differs and gives nothing.
struct CsfSites
{
	std::uintptr_t              advance = 0;
	std::vector<std::uintptr_t> callers;  // in the order of kAdvanceCallers
};

std::optional<std::uintptr_t> findAdvance(const ModuleImage& image)
{
	const auto calls = findPerkEntryCalls(image);
	if (calls.size() != 1) {
		SKSE::log::error("CSF: expected one Mod Skill Use call of HandleEntryPoint in CustomSkills.dll, found {}",
			calls.size());
		return std::nullopt;
	}
	const auto call = calls.front();
	const auto advance = functionAt(image, call);
	if (!advance || advance->begin != kAdvanceRva || call - image.base - advance->begin != kPerkEntryOffset) {
		SKSE::log::error("CSF: Skill::Advance's perk entry call is at RVA {:#x}, not at {:#x} + {:#x} as in CSF 3.2.0",
			call - image.base, kAdvanceRva, kPerkEntryOffset);
		return std::nullopt;
	}
	if (!contains(codeAt(call + kIndirectCallLength, kLevelLoadScanLength), kLoadLevelGlobal)) {
		SKSE::log::error("CSF: Skill::Advance does not load the level global from Skill + {:#x} as CSF 3.2.0 does",
			kSkillLevelOffset);
		return std::nullopt;
	}
	SKSE::log::info("CSF: Skill::Advance at RVA {:#x}, its perk entry call at + {:#x}, as in CSF 3.2.0", kAdvanceRva,
		kPerkEntryOffset);
	return image.base + kAdvanceRva;
}

std::optional<CsfSites> findCsfSites(const ModuleImage& image)
{
	const auto advance = findAdvance(image);
	if (!advance) {
		return std::nullopt;
	}
	auto calls = findCallsTo(image, *advance);
	std::ranges::sort(calls);
	std::vector<std::uint32_t> rvas;
	for (const auto call : calls) {
		rvas.push_back(static_cast<std::uint32_t>(call - image.base));
	}
	const bool same = std::ranges::equal(rvas, kAdvanceCallers, {}, {}, &Caller::rva);
	if (!same) {
		std::string found;
		for (const auto rva : rvas) {
			found += std::format("{}{:#x}", found.empty() ? "" : ", ", rva);
		}
		SKSE::log::error("CSF: Skill::Advance is called at [{}], not at the five calls of CSF 3.2.0", found);
		return std::nullopt;
	}
	for (std::size_t i = 0; i < calls.size(); ++i) {
		const auto& caller = kAdvanceCallers[i];
		if (passesIsUse(calls[i]) != caller.isUse) {
			SKSE::log::error("CSF: the call of Skill::Advance at RVA {:#x} ({}) is not {} as in CSF 3.2.0", caller.rva,
				caller.name, kindText(caller.isUse));
			return std::nullopt;
		}
	}
	return CsfSites{ .advance = *advance, .callers = std::move(calls) };
}

// --- The trampoline near CustomSkills.dll ------------------------------------------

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

// Never released: the hooks jump through it until the game ends.
SKSE::Trampoline g_csfTrampoline{ "CSF" };
std::uintptr_t   g_csfTrampolineBase = 0;

bool createCsfTrampoline(const ModuleImage& image)
{
	// Near the end of the DLL, as SKSE does for the game.
	void* memory = allocateNear(image.base + image.size, kCsfTrampolineSize);
	if (memory == nullptr) {
		SKSE::log::error("CSF: no memory for a trampoline within reach of CustomSkills.dll");
		return false;
	}
	g_csfTrampoline.set_trampoline(memory, kCsfTrampolineSize);
	g_csfTrampolineBase = reinterpret_cast<std::uintptr_t>(memory);
	SKSE::log::info("CSF: trampoline at {:#x}, {:#x} bytes", reinterpret_cast<std::uintptr_t>(memory),
		kCsfTrampolineSize);
	return true;
}

bool trampolineInReach(std::uintptr_t from)
{
	return inRel32(from, g_csfTrampolineBase) && inRel32(from, g_csfTrampolineBase + kCsfTrampolineSize);
}

// --- CSF's Skill ---------------------------------------------------------------------

using CsfSkill = std::byte;

template <class T>
T readAt(const CsfSkill* skill, std::size_t offset)
{
	T value{};
	std::memcpy(&value, skill + offset, sizeof(value));
	return value;
}

// The skill's ID, read as an MSVC std::string; nullopt when its size or
// capacity do not fit that layout.
std::optional<std::string> skillId(const CsfSkill* skill)
{
	if (skill == nullptr) {
		return std::nullopt;
	}
	const auto size = readAt<std::size_t>(skill, kSkillIdOffset + kStringSizeOffset);
	const auto capacity = readAt<std::size_t>(skill, kSkillIdOffset + kStringCapacityOffset);
	if (size > capacity || capacity < kStringInPlaceCapacity || size > kMaxSkillIdLength) {
		return std::nullopt;
	}
	const auto* text = capacity > kStringInPlaceCapacity ? readAt<const char*>(skill, kSkillIdOffset) :
	                                                       reinterpret_cast<const char*>(skill + kSkillIdOffset);
	if (text == nullptr) {
		return std::nullopt;
	}
	return std::string{ text, size };
}

std::optional<std::int32_t> levelOf(const CsfSkill* skill)
{
	const auto* global = skill != nullptr ? readAt<const RE::TESGlobal*>(skill, kSkillLevelOffset) : nullptr;
	if (global == nullptr) {
		return std::nullopt;
	}
	return skillLevel(global->value);
}

// --- Training ------------------------------------------------------------------------

// Both parts are set once and never cleared; training needs both.
std::atomic<bool>          g_hooksInstalled{ false };
std::atomic<bool>          g_sinkRegistered{ false };
std::atomic<CsfInterface*> g_interface{ nullptr };
// Written before g_hooksInstalled is set, and only read after it is.
CsfSkillKeys g_keys;

bool trainingOn()
{
	return g_hooksInstalled && g_sinkRegistered;
}

// The hooked call of Advance that is open, for the sink.
struct OpenCall
{
	const CsfSkill* skill = nullptr;
	bool            isUse = false;
};

thread_local SkillAdvanceCalls<OpenCall> t_calls;

void train(std::string_view cause, const std::string& id, const std::vector<std::int32_t>& levels)
{
	if (levels.empty()) {
		return;
	}
	const auto key = g_keys.find(id);
	if (!key) {
		SKSE::log::warn("{}: CSF skill {} has no key (no single CSF config in {} defines it); trains nothing",
			cause, id, kCsfConfigFolder);
		return;
	}
	trainSkillLevels(cause, *key, levels);
}

using Advance = void (*)(CsfSkill*, float, RE::TESForm*, bool, bool);
Advance g_advance = nullptr;

// The use whose XP the perk entry hook is about to see.
thread_local SkillUseMark<const CsfSkill*> t_use;

// Calls Advance, marked as a use unless it is a whole level.
void callAdvance(CsfSkill* skill, float magnitude, RE::TESForm* object, bool isSkillUse, bool hideNotification)
{
	const SkillUseMark<const CsfSkill*>::Scope use(t_use, isSkillUse ? std::optional{ skill } : std::nullopt);
	g_advance(skill, magnitude, object, isSkillUse, hideNotification);
}

// Closes the hooked call however Advance returns.
class CallScope
{
public:
	CallScope() = default;
	CallScope(const CallScope&) = delete;
	CallScope& operator=(const CallScope&) = delete;
	~CallScope() { t_calls.end(); }
};

// Replaces each direct call of Skill::Advance.
void advanceCall(CsfSkill* skill, float magnitude, RE::TESForm* object, bool isSkillUse, bool hideNotification)
{
	const auto id = trainingOn() ? skillId(skill) : std::nullopt;
	const auto before = id ? levelOf(skill) : std::nullopt;
	if (!before) {
		callAdvance(skill, magnitude, object, isSkillUse, hideNotification);
		return;
	}
	const auto thread = REX::W32::GetCurrentThreadId();
	// Levels an open call of the same skill reached before this one.
	train("CSF skill increase", *id, t_calls.begin(*id, OpenCall{ .skill = skill, .isUse = isSkillUse }, *before));
	std::optional<std::int32_t> after;
	std::vector<std::int32_t>   missed;
	{
		const CallScope scope;
		callAdvance(skill, magnitude, object, isSkillUse, hideNotification);
		after = levelOf(skill);
		if (after) {
			missed = t_calls.reach(*id, *after);
		}
	}
	if (after > before) {
		SKSE::log::info("CSF Advance of {} ({}, magnitude {}) on thread {}: level {} -> {}", *id, kindText(isSkillUse),
			magnitude, thread, *before, *after);
	} else {
		SKSE::log::debug("CSF Advance of {} ({}, magnitude {}) on thread {}: level {}", *id, kindText(isSkillUse),
			magnitude, thread, *before);
	}
	if (!missed.empty()) {
		SKSE::log::warn("CSF Advance of {} ({}) on thread {} reached levels {} to {} without a SkillIncreaseEvent",
			*id, kindText(isSkillUse), thread, missed.front(), missed.back());
		train("CSF Advance", *id, missed);
	}
}

// --- Skill XP ------------------------------------------------------------------------

using HandleEntryPoint = void (*)(std::uint32_t, RE::Actor*, float*);
// CSF's own pointer to HandleEntryPoint, which the replaced call went
// through. It is read at each call. Set before the call is patched.
const HandleEntryPoint* g_handleEntryPoint = nullptr;

// Replaces Advance's Mod Skill Use call, for uses and whole levels, reached
// through the stub (kPerkEntryStub). An Advance call whose caller is not
// hooked is marked by nothing, so it gets no factor.
void csfPerkEntryCall(std::uint32_t entryPoint, RE::Actor* owner, float* xp, const CsfSkill* skill)
{
	const auto  use = t_use.take();
	const float before = *xp;
	(*g_handleEntryPoint)(entryPoint, owner, xp);
	const auto id = skillId(skill);
	if (!id) {
		return;
	}
	const auto         key = g_keys.find(*id);
	const SkillXpAward award{ .path = SkillXpPath::Csf, .skill = key ? *key : *id, .key = key, .before = before, .after = *xp };
	if (use != skill) {
		testLogSkillXpGrant(award);
		return;
	}
	*xp = multiplySkillUseXp(award);
}

// --- CSF's level-up events -----------------------------------------------------------

class CsfSkillIncreases final : public RE::BSTEventSink<CsfSkillIncreaseEvent>
{
public:
	RE::BSEventNotifyControl ProcessEvent(const CsfSkillIncreaseEvent* event,
		RE::BSTEventSource<CsfSkillIncreaseEvent>*) override
	{
		if (event == nullptr || event->skillId == nullptr || !trainingOn()) {
			return RE::BSEventNotifyControl::kContinue;
		}
		const std::string id{ event->skillId };
		const auto        thread = REX::W32::GetCurrentThreadId();
		const auto*       call = t_calls.innermost(id);
		if (call == nullptr) {
			SKSE::log::info("CSF skill increase of {} on thread {} outside a hooked Advance call; trains nothing", id,
				thread);
			return RE::BSEventNotifyControl::kContinue;
		}
		const auto level = levelOf(call->source.skill);
		if (!level) {
			SKSE::log::warn("CSF skill increase of {} on thread {}: its level is no number; trains nothing", id, thread);
			return RE::BSEventNotifyControl::kContinue;
		}
		const bool isUse = call->source.isUse;
		const auto levels = t_calls.reach(id, *level);
		SKSE::log::info("CSF skill increase of {} to level {} ({}) on thread {}, {} level(s) to train", id, *level,
			kindText(isUse), thread, levels.size());
		train("CSF skill increase", id, levels);
		return RE::BSEventNotifyControl::kContinue;
	}
};

CsfSkillIncreases g_csfSkillIncreases;

void onCsfMessage(SKSE::MessagingInterface::Message* message)
{
	if (message == nullptr || message->type != kCsfInterfaceMessage || message->data == nullptr) {
		return;
	}
	const auto thread = REX::W32::GetCurrentThreadId();
	if (message->dataLen < sizeof(std::uint32_t)) {
		SKSE::log::error("CSF: interface message of {} bytes on thread {}; CSF skills train no stats", message->dataLen,
			thread);
		return;
	}
	auto* const csf = static_cast<CsfInterface*>(message->data);
	if (csf->interfaceVersion != kCsfInterfaceVersion || message->dataLen < sizeof(CsfInterface)) {
		SKSE::log::error("CSF: interface version {} ({} bytes) on thread {}, not version {}; CSF skills train no stats",
			csf->interfaceVersion, message->dataLen, thread, kCsfInterfaceVersion);
		return;
	}
	if (g_interface.exchange(csf) != nullptr) {
		SKSE::log::warn("CSF: interface received again on thread {}; the sink stays registered once", thread);
		return;
	}
	auto* const source = static_cast<RE::BSTEventSource<CsfSkillIncreaseEvent>*>(
		csf->getEventDispatcher(kCsfSkillIncreaseDispatcher));
	if (source == nullptr) {
		SKSE::log::error("CSF: interface version {} has no SkillIncreaseEvent source; CSF skills train no stats",
			csf->interfaceVersion);
		return;
	}
	source->AddEventSink(&g_csfSkillIncreases);
	g_sinkRegistered = true;
	SKSE::log::info(
		"CSF: interface version {} received on thread {}; registered the sink of its SkillIncreaseEvent "
		"(dispatcher {})",
		csf->interfaceVersion, thread, kCsfSkillIncreaseDispatcher);
}

void readKeys()
{
	g_keys = readCsfSkillKeys(std::filesystem::path{ kCsfConfigFolder });
	for (const auto& problem : g_keys.problems()) {
		SKSE::log::warn("CSF config: {}", problem);
	}
	SKSE::log::info("CSF configs in {}: {} skill key(s)", kCsfConfigFolder, g_keys.size());
}

bool writeHooks(const CsfSites& sites, const ModuleImage& image)
{
	for (const auto call : sites.callers) {
		if (!trampolineInReach(call + kCallLength)) {
			SKSE::log::error("CSF: the call of Skill::Advance at RVA {:#x} is out of the trampoline's reach",
				call - image.base);
			return false;
		}
	}
	g_advance = reinterpret_cast<Advance>(sites.advance);
	for (std::size_t i = 0; i < sites.callers.size(); ++i) {
		g_csfTrampoline.write_call<kCallLength>(sites.callers[i], &advanceCall);
		const auto& caller = kAdvanceCallers[i];
		SKSE::log::info("CSF: hooked the call of Skill::Advance at RVA {:#x}, {}, {}", caller.rva, caller.name,
			kindText(caller.isUse));
	}
	return true;
}

// Finds and hooks the calls of Advance. Returns Advance's address, or nullopt
// when nothing was hooked.
std::optional<std::uintptr_t> installAdvanceCallHooks(const ModuleImage& image)
{
	const auto sites = findCsfSites(image);
	if (!sites) {
		SKSE::log::error("CSF: not CSF 3.2.0's code; CSF skills train no stats this session");
		return std::nullopt;
	}
	if (!createCsfTrampoline(image)) {
		SKSE::log::error("CSF: the Advance calls are not hooked; CSF skills train no stats this session");
		return std::nullopt;
	}
	readKeys();
	if (!writeHooks(*sites, image)) {
		SKSE::log::error("CSF: the Advance calls are not hooked; CSF skills train no stats this session");
		return std::nullopt;
	}
	g_hooksInstalled = true;
	SKSE::log::info("CSF: hooked {} calls of Skill::Advance (4 uses, 1 grant); the SkillIncreaseEvent sink is {}",
		sites->callers.size(), g_sinkRegistered ? "registered" : "not registered yet");
	return sites->advance;
}

// Whether Advance holds its Skill in r14 at its perk entry call. findAdvance()
// checked the call itself, and the use of r14 after it.
bool holdsSkillInR14(std::uintptr_t advance)
{
	return findAll(codeAt(advance, kPerkEntryOffset), kMoveSkillToR14).size() == 1;
}

// Checks and hooks Advance's perk entry call, which needs the Advance call
// hooks to tell a use from a whole level. Returns false, and leaves the call
// as it is, if it cannot be hooked; the Advance call hooks are not touched.
bool installPerkEntryHook(const ModuleImage& image, std::uintptr_t advance)
{
	if (!withService([](const StatsService& /*service*/) {})) {
		SKSE::log::warn("CSF: there is no stats service for the skill XP");
		return false;
	}
	const auto call = advance + kPerkEntryOffset;
	if (!holdsSkillInR14(advance)) {
		SKSE::log::error(
			"CSF: Skill::Advance does not move its Skill to r14 once before its perk entry call, as CSF "
			"3.2.0 does");
		return false;
	}
	const auto room = checkTrampoline(g_csfTrampoline, kPerkEntryStubSize + kIndirectCallPointerSize,
		std::array{ call + kIndirectCallLength });
	if (!room) {
		SKSE::log::error("CSF: the perk entry call at RVA {:#x}: {}", call - image.base, room.error());
		return false;
	}
	auto* const stub = static_cast<std::byte*>(g_csfTrampoline.allocate(kPerkEntryStubSize));
	const auto  target = reinterpret_cast<std::uintptr_t>(&csfPerkEntryCall);
	std::memcpy(stub, kPerkEntryStub.data(), kPerkEntryStub.size());
	std::memcpy(stub + kPerkEntryStub.size(), &target, sizeof(target));
	const auto slot = callSlot(call);
	g_handleEntryPoint = reinterpret_cast<const HandleEntryPoint*>(slot);
	g_csfTrampoline.write_call<kIndirectCallLength>(call, reinterpret_cast<std::uintptr_t>(stub));
	// SKSE's write fails silently when the code cannot be made writable.
	if (callSlot(call) == slot) {
		SKSE::log::error("CSF: the perk entry call at RVA {:#x} could not be written", call - image.base);
		return false;
	}
	SKSE::log::info(
		"CSF: hooked Skill::Advance's perk entry call at + {:#x}, with the Skill from r14; the learning bonus and "
		"the skill XP modifiers are on for CSF skills",
		kPerkEntryOffset);
	return true;
}
}

void registerCsfListener()
{
	if (!SKSE::GetMessagingInterface()->RegisterListener(kCsfSender, onCsfMessage)) {
		SKSE::log::info("CSF: no listener for {} (not loaded); CSF skills train no stats", kCsfSender);
		return;
	}
	SKSE::log::info("CSF: listening for the interface of {}", kCsfSender);
}

void installCsfSkillHooks()
{
	const auto thread = REX::W32::GetCurrentThreadId();
	const auto image = moduleImage(kCsfModule);
	if (!image) {
		SKSE::log::info("CSF: CustomSkills.dll is not loaded; CSF skills train no stats");
		return;
	}
	SKSE::log::info("CSF: CustomSkills.dll at {:#x}, {:#x} bytes; installing on thread {}", image->base, image->size,
		thread);
	const auto advance = installAdvanceCallHooks(*image);
	if (!advance || !installPerkEntryHook(*image, *advance)) {
		SKSE::log::error(
			"CSF: the perk entry call is not hooked; the learning bonus and the skill XP modifiers are off for CSF "
			"skills this session");
	}
}

bool advanceCsfSkill(const std::string& skill, float magnitude)
{
	auto* const csf = g_interface.load();
	if (csf == nullptr) {
		return false;
	}
	csf->advanceSkill(skill.c_str(), magnitude);
	return true;
}

bool incrementCsfSkill(const std::string& skill, std::uint32_t count)
{
	auto* const csf = g_interface.load();
	if (csf == nullptr) {
		return false;
	}
	csf->incrementSkill(skill.c_str(), count);
	return true;
}
}
