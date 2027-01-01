#pragma once

#include "BreathDuration.h"
#include "CritChance.h"
#include "DamageRedirection.h"
#include "FallDamage.h"
#include "SkillXp.h"

#include "tom/stats/core/skill_xp.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace RE
{
class ActiveEffect;
class Actor;
class ButtonEvent;
class GFxMovieView;
class HitData;
class MenuCursor;
class MessageBoxData;
class TESObjectREFR;
class TESObjectWEAP;
}

namespace tom::stats
{
struct KeyContext;
struct MessageBox;
struct MenuView;

// Hooks for the in-game checks (modules/stats/tests/ingame/). Only a test build
// has them (CMake option TOM_STATS_TEST_HOOKS, TestHooks.cpp); in every other
// build they do nothing (NoTestHooks.cpp).

// Logs that this is a test build and which failures it forces (below). Call
// once, at plugin load.
void testLogBuild();

// After a load: if the file kTestChangeFile names exists in the game folder,
// sets a fixed, known change on the player through the service, where the
// API (A1) will later make one. Then logs the player as testLogPlayer() does.
void testAfterLoad();

// Logs everything the service holds for the player, its contributions
// included, with `when` in each line.
void testLogPlayer(std::string_view when);

// The version a save gives the STAT record it writes from the service:
// kStatsRecordVersion, or one more while the file kTestNewerFile names exists,
// so the next load sees a record of a newer build.
[[nodiscard]] std::uint32_t testStatsRecordVersion();

// Logs the actor's Health, Magicka and Stamina as the game holds them: the
// value, the base and each modifier, with `when` in each line. The AvApplier
// calls it right after it applied the actor's AvDeltas, on the same thread.
void testLogActorValues(std::string_view when, RE::Actor& actor);

// Logs what the skill XP hooks (SkillXp.h) did with one award, with the
// thread. For a use, `factor` is nullopt when there is no service or the
// player has no stats, and `added` is the XP the game gets.
void testLogSkillXpUse(const SkillXpAward& award, const std::optional<SkillUseFactor>& factor, float added);
void testLogSkillXpGrant(const SkillXpAward& award);

// Log what the damage hooks (DamageRedirection.h) see. A hit and a magic effect
// log what deals the damage, before the game's DoDamage; then each Health
// change in DoDamage logs its split and what the actor has left, after the
// change. Damage of no kind, such as a fall, logs only the change.
void testLogHit(const RE::HitData& hit);
void testLogEffect(const RE::ActiveEffect& effect, bool poison);
void testLogDamage(RE::Actor& actor, const RE::Actor* source, const RedirectedDamage& damage);

// Log what the crit hooks (CritChance.h) did with one attack. The crit of a
// weapon comes with the game's roll, once testHookCritRoll() hooked it.
void testLogWeaponCrit(const RE::Actor& attacker, const RE::Actor* target, const RE::TESObjectWEAP* weapon,
	const WeaponCrit& crit);
void testLogSpellCrit(const RE::ActiveEffect& effect, const RE::Actor& caster, const RE::TESObjectREFR* target,
	const SpellCrit& crit);

// Logs what the breath hook (BreathDuration.h) does with an actor, with the
// thread: when its breath begins to fall, every 5 s, when the factor changes,
// when it is used up and when the game refills it. It is called at every
// update of every actor.
void testLogBreath(const RE::Actor& actor, const BreathUpdate& update);

// Logs what the fall damage hook (FallDamage.h) did with one fall, with the
// Health the actor has before it. testLogDamage() logs the damage that comes of
// it, after the difficulty multiplier.
void testLogFall(RE::Actor& actor, const MitigatedFall& fall);

// Log what a message box (MessageBox.h) shows before it is queued, the button
// that answers it, and that it went away without an answer. The test build also
// logs when the game's message box menu opens and closes.
void testLogBox(const MessageBox& box, const RE::MessageBoxData& data);
void testLogBoxAnswer(std::string_view name, std::size_t button);
void testLogBoxUnanswered(std::string_view name);

// Logs a key or gamepad button that goes down, with its SKSE key code: every one
// in the skills menu, in the stat menu or while a message box waits. The stat
// menu counts as a message box that waits.
void testLogKey(const RE::ButtonEvent& button, std::uint32_t keyCode, const KeyContext& context);

// Log what the stat menu (StatMenu.h) does: the mouse's place that the movie got
// as the menu opened, next to the game's cursor; the panel's size after FitPages()
// got this many arguments, the page on screen with the button highlighted and
// its texts, and a press that counts, with the time since the page appeared and the mouse's place
// on the stage of 1280x720.
void testLogMenuMouse(const RE::MenuCursor& cursor, const RE::GFxMovieView& movie);
void testLogMenuFit(const MenuView& view, std::size_t arguments, const RE::GFxMovieView& movie);
void testLogMenuPage(const MenuView& view, const RE::GFxMovieView& movie);
void testLogMenuAnswer(std::size_t button, std::chrono::milliseconds shownFor, const RE::GFxMovieView& movie);

// Registers keys that open the stat menu with boxes of the test's own, each a
// StatBoxModel over stats of its own, so they change nothing of the player's.
// The keys work while the skills menu or the stat menu is open: 1 to 8 open the
// boxes that TestStatMenu.cpp describes, U asks for boxes 1 and 2 right after
// each other, N queues a message box of the game, and H makes the game hide the
// stat menu, without a press. L does change the player: it calls
// handlePlayerLevelUp() (LevelUps.h) for one level-up, as the hook does, without
// the level itself. Call once, at kDataLoaded.
void testRegisterMenuKeys();

// The most buttons of a stat box page: `asked`, or what the test command
// "buttons" set.
[[nodiscard]] std::size_t testMaxButtons(std::size_t asked);

// Hooks the game's crit roll, only to log it. It takes the trampoline memory
// that testTrampolineSize() asks for on top of the plugin's.
void                      testHookCritRoll(const AddressLookup& ids);
[[nodiscard]] std::size_t testTrampolineSize();

// When a menu closes, runs the commands of the file kTestCsfFile names
// through the interface of Custom Skills Framework (CSF), once for each
// change of the file: one per line, "advance <skill ID> <magnitude>" or
// "increment <skill ID> <count>". Two more change the stats service, as the
// API (A1) will: "modifier <stat> <amount>" sets a modifier on the player's
// stat, and "skillxp <skill key> <m>" an XP modifier on the skill's XP, each
// under the test's key; an amount of 0 undoes it. Three are for the damage
// redirection: "place <NPC form ID> <count>" places NPCs at the player and logs
// their reference IDs, "npc <reference ID> <amount> [stat]" gives an NPC stats,
// if it has none, and sets the test's modifier on its END or the stat named, and "difficulty player
// <0 to 5>" sets the difficulty the menu sets. One is
// for the crits: "critshift <name> <amount>" sets a crit shift under the test's
// key and the name, which returns the amount, also nan, inf or -inf, at every
// attack; 0 removes it. Five are for the stat box: "register <stat> <0 or 1>"
// registers a stat that the stats table has, with free points for 1; "claim
// <owner> 1" claims point assignment until the game ends; "points player <n>"
// sets the free points pending; "active <stat> <n>" sets the player's active
// points of the stat; and "buttons box <n>" sets the most buttons of a page, 0
// for the plugin's own. The skyrim-mcp bridge can neither call
// CSF's interface nor open the console, but it can close a menu. Call once,
// at kDataLoaded.
void testRegisterCsfCommands();

// Failed hook installs and lookups (Stats plan, G6a to G8), as the file
// kTestFailFile names asks for them, one per line; without the file, none. It
// is read once, at plugin load. The test hooks themselves look addresses up
// unchecked, so they still work with an ID forced missing.
//
// - "library <file>": the plugin checks this file as the Address Library.
// - "id <ID>": the Address Library has no such ID.
// - "trampoline <DLL or exe> <none, far or a number of bytes>": the
//   trampoline near that module gets no memory, memory out of its reach, or
//   that size.
// - "write <ID> <hex offset>", "write csf <hex RVA>": the call there cannot be
//   written.
//   For "write <ID> 0" with the ID of a virtual table, its first function.
// - "site <ID>": the damage, crit, breath or fall call to hook in the function
//   with that ID is not found, or the function in the virtual table with that ID
//   is not the game's. With 39351, the bytes before the breath call are not
//   found, though the call is.
// - "skill-id": CSF skills' IDs cannot be read.
// - "level-ups": no level-up is the last of its batch (LevelUps.cpp), as when
//   the skills menu closes between two of them.
// - "menu-hide": the first request to close the stat menu is lost, as when the
//   game's queue for the UI is full (StatMenu.cpp).

// The Address Library file to check in place of `real`.
[[nodiscard]] std::filesystem::path testAddressLibrary(const std::filesystem::path& real);

[[nodiscard]] bool testMissesId(std::uint64_t id);

// The memory to look for in place of `asked`, for a trampoline near `module`;
// nullopt for none.
struct TrampolineMemory
{
	std::uintptr_t moduleEnd = 0;  // within 2 GB of this address
	std::size_t    size = 0;
};
[[nodiscard]] std::optional<TrampolineMemory> testTrampolineMemory(std::string_view module,
	const TrampolineMemory&                                                         asked);

// Whether the write to the call at this address is left out.
[[nodiscard]] bool testFailsWrite(std::uintptr_t call);

// Whether the call to hook in the function with this ID is not found.
[[nodiscard]] bool testHidesSite(std::uint64_t function);

[[nodiscard]] bool testHidesSkillIds();

[[nodiscard]] bool testHoldsLevelUps();

// Whether this request to close the stat menu is lost.
[[nodiscard]] bool testLosesMenuHide();
}
