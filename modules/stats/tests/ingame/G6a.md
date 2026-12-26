# G6a in-game check: failed hook installs are only logged

Steps for the `in-game` and `log` verification of [G6a](../../../../docs/stats/PLAN.md#g6a-failed-hook-installs-are-only-logged). They run from the main session only ([CLAUDE.md#workflow](../../../../CLAUDE.md#workflow)), in the install of [G4.md](G4.md): Experience, CSF 3.2.0, Beyond Mastery, SkyUI and skyrim-acrobatics-ng.

Everything below is a **requirement**: what the code and [PRD §8](../../../../docs/stats/PRD.md#8-constraints) say must happen. What a run showed goes under [Observed](#observed) only.

## Setup

- **Test DLL and mod folder:** as in [G2.md#setup](G2.md#setup), with `g4-csf.json` of [G4.md#setup](G4.md#setup) in place for every run.
- **Failure file** `SKSE/Plugins/trials-of-mastery-stats-test-fail.txt` in the mod folder, written before the game starts. The test DLL reads it once, at plugin load, and makes the named installs fail; what each line does is in [TestHooks.h](../../plugin/src/TestHooks.h). For each line it logs `Test: forces a failure: <line>`; a line it does not know logs `Test: "<line>" in … is no failure to force (TestHooks.h); skipped` and makes the run void. The offsets below are those of Skyrim 1.7.104 and CSF 3.2.0.
- **Marker file** `trials-of-mastery-stats-test-change.txt` ([G2.md#setup](G2.md#setup)): only for the first load of run 1.
- **Command file** `trials-of-mastery-stats-test-csf.txt`: as in [G6.md#setup](G6.md#setup), with no menu left open. After a load, write it only once the screen has faded in: the Fader Menu closing runs the commands too.
- **Truncated library**, for run 8: `head -c 1000000 versionlib-1-7-104-0.bin > trials-of-mastery-stats-test-library.bin`, with the first file taken from the install's `Data/SKSE/Plugins/` and the second written to the mod folder's `SKSE/Plugins/`. The real library stays as it is, since the other plugins need it.

The log is `Documents/My Games/Skyrim Special Edition/SKSE/trials-of-mastery-stats.log`.

**In every run:** no message box from a plugin or from SKSE, no crash log, and the game reaches `qasmoke`. The vanilla "Leveling Up" tutorial is a box of the game itself; where the level-up is vanilla, it may show.

### Checks the runs name

- **Vanilla level-up** (level-up hook off). `load tomg6abase`: `Test after the load: … pending points 2`, DEX `accumulated 3, active 2`. Write down `player.getbaseav Health`. `player.setlevel 4`, `player.advlevel 200`, open the skills menu. The vanilla LevelUp menu shows (screenshot); choose Health at each level-up, at least to level 5. Base Health is 10 higher per level-up. The log has no `Level-up to level`, `LevelUp menu suppressed`, `tutorial skipped` or `Stat box:` line. With the diagnostics on, it has `LevelIncrease event, new level 5 …` and `LevelUp Menu opened on thread <T>: …`. Then `save tomg6alevel`, `load tomg6alevel`: `pending points 2` and DEX `accumulated 3, active 2` again, so no free points and no advance at level 5 (N 5).
- **Hooked level-up** (level-up hook on). The same commands: no LevelUp menu, base Health unchanged, `Level-up to level 5 on thread <T>: +3 free points, 5 pending; advanced every stat (a multiple of N 5)` (5 pending if it is the first level-up of the run), and a `Stat box: would open now …` line.
- **XP hook on or off, One-Handed.** `player.setlevel 50`, `player.setav onehanded 25`. Command file `skillxp OneHanded -1`, which makes the factor 0. `player.advskill onehanded 3000`:
  - hook on: `Test skill XP (vanilla): OneHanded, a use, … factor x0 …, 0 added`, and `player.getbaseav onehanded` stays 25;
  - hook off: no `Skill XP (vanilla)` or `Test skill XP (vanilla)` line, and One-Handed rises, since the use gets the game's XP.
- **XP hook on or off, acrobatics.** `set SkyrimAcrobaticsLevel to 0`. Command file `skillxp skyrimacrobatics:acrobatics -1`, then `advance acrobatics 10`, then `show SkyrimAcrobaticsLevel`:
  - hook on: a `Test skill XP (CSF): skyrimacrobatics:acrobatics, a use, …, 0 added` line, and the level stays 0;
  - hook off: no `Skill XP (CSF)` or `Test skill XP (CSF)` line, and the level rises.
- **Vanilla training on or off.** Raise One-Handed with `player.advskill onehanded 3000`, with its XP modifier at 0 or its XP hook off. On: `Skill increase of OneHanded to level <L> …` and `skill increase: OneHanded level <L> …: STR +…` per level. Off: neither line.
- **CSF training on or off.** Raise acrobatics with `advance acrobatics 10`, with its XP modifier at 0 or its XP hook off. On: `CSF skill increase of acrobatics to level <L> (a use) …` and one `CSF skill increase: skyrimacrobatics:acrobatics level <l> …: DEX +…` line per level, each level once. Off: no line that starts with `CSF skill increase` or `CSF Advance`.

"Off for the session" lines, in short:

- **G5 off:** `The vanilla LevelUp menu is not replaced: level-ups keep the vanilla reward, grant no free stat points and advance no stats this session`;
- **G4 vanilla off:** `Skill training: <reason>; vanilla skills train no stats this session`;
- **G4 CSF off:** `CSF: the Advance calls are not hooked; CSF skills train no stats this session`;
- **G6 vanilla off:** `Skill XP: the hooks are not installed; the learning bonus and the skill XP modifiers are off for vanilla skills this session`;
- **G6 CSF off:** `CSF: the perk entry call is not hooked; the learning bonus and the skill XP modifiers are off for CSF skills this session`.

## Runs

Each run starts the game in `qasmoke` and ends with a stop. A run forces failures of different features at once, so that each start covers several. "On" and "off" name the checks above; a feature that is on logs the install lines of [G4.md](G4.md), [G5.md](G5.md) and [G6.md](G6.md), run 1.

1. **Normal install.** No failure file; marker file present.
   - The install lines of G4.md, G5.md and G6.md, run 1, and no line that says a hook is off.
   - `save tomg6afirst`, `load tomg6afirst` (this load sets the test change), `save tomg6abase`. Remove the marker file.
   - Hooked level-up; both XP hooks on; then both XP modifiers back to 0 (`skillxp OneHanded 0`, `skillxp skyrimacrobatics:acrobatics 0`), vanilla and CSF training on.
2. **G5 in part; the vanilla training event; the CSF perk entry write.** Failure file:

   ```txt
   write 52510 ffa
   id 40320
   write csf 4cc3b
   ```

   - `The level-up tutorial call at StatsMenu::ProcessMessage + 0xffa could not be written; the hooked LevelUp menu call only opens the vanilla menu`, then G5 off.
   - `Skill training: the Address Library has no ID 40320; vanilla skills train no stats this session`.
   - `CSF: the perk entry call at RVA 0x4cc3b could not be written`, then G6 CSF off, after the five `CSF: hooked the call …` lines.
   - Vanilla level-up, although one of the two calls is hooked. XP hook on for One-Handed, off for acrobatics. Vanilla training off, CSF training on.
3. **G4's CSF hooks in part; G6 in part.** Failure file:

   ```txt
   write csf 319f3
   write 40488 25
   ```

   - `Skill XP: the use's call of the skill XP routine at 40488 + 0x25 could not be written; the hooked Mod Skill Use call only calls the game's function`, then G6 vanilla off.
   - `CSF: the call of Skill::Advance at RVA 0x319f3, SkillUse::UseSkill, could not be written; the 2 call(s) hooked before it only call Skill::Advance`, then G4 CSF off and G6 CSF off, each once. No `CSF: hooked the call …` line.
   - Hooked level-up. Both XP hooks off. Vanilla training on. CSF training off, although `advance acrobatics 10` comes through the first of the two hooked calls (0x15394): no line per use or level-up.
4. **Trampolines too small.** Failure file:

   ```txt
   trampoline SkyrimSE.exe 28
   trampoline CustomSkills.dll 14
   ```

   - G5's install lines: its two jumps take the 28 bytes. `Skill XP: the trampoline has 0 free bytes, not the 28 needed`, then G6 vanilla off.
   - `CSF: trampoline at 0x…, 0xe bytes`, the five `CSF: hooked the call …` lines, `CSF: the perk entry call at RVA 0x4cc3b: the trampoline has 0 free bytes, not the 25 needed`, then G6 CSF off.
   - Hooked level-up. Both XP hooks off. Vanilla and CSF training on.
5. **Trampoline out of reach; no memory near CSF; a diagnostics event.** Failure file:

   ```txt
   trampoline SkyrimSE.exe far
   trampoline CustomSkills.dll none
   id 40319
   ```

   - `Level-up diagnostics: the Address Library has no ID 40319; LevelIncrease events are not logged`.
   - `Level-up hook: the trampoline at 0x… is out of reach of the call that ends at 0x…`, then G5 off; `Skill XP: the trampoline at 0x… is out of reach of the call that ends at 0x…`, then G6 vanilla off. If the log has the `no memory` line of run 6 instead, the far address was not free: write it down, the run did not check the reach.
   - `CSF: no memory for a trampoline within reach of CustomSkills.dll`, then G4 CSF off and G6 CSF off.
   - Vanilla level-up, without the `LevelIncrease event` line. Both XP hooks off. Vanilla training on, CSF training off.
6. **No memory near the game; missing IDs of G5 and of the perk entry.** As run before G6b: since then, `id 403521` turns the whole module off ([G6b.md](G6b.md), run 2). To repeat this run, leave that line out; the lines below then do not name 403521, and the level-up diagnostics are on. Failure file:

   ```txt
   trampoline SkyrimSE.exe none
   id 51916
   id 403521
   id 23526
   ```

   - At plugin load: `no memory for a trampoline within reach of SkyrimSE.exe; the hooks in the game's code will not be installed`.
   - `Level-up diagnostics: the Address Library has no ID 403521; the menus are not logged` and `Level-up diagnostics: the Address Library has no ID 403521; LevelIncrease events are not logged`.
   - `Level-up hook: the Address Library has no ID 51916, 403521`, then G5 off.
   - `Skill XP: the Address Library has no ID 23526`, then G6 vanilla off.
   - `CSF: the Address Library has no ID 23526; CSF skills train no stats this session`, then G6 CSF off.
   - Vanilla level-up, without the two diagnostics lines. Both XP hooks off. Vanilla training on, CSF training off.
7. **The first write of G5 and of G6; CSF skills without a readable ID.** Failure file:

   ```txt
   write 52510 1012
   write 41561 158
   skill-id
   ```

   - `The call that opens the LevelUp menu at StatsMenu::ProcessMessage + 0x1012 could not be written`, then G5 off.
   - `Skill XP: the Mod Skill Use call at 41561 + 0x158 could not be written`, then G6 vanilla off.
   - All CSF install lines, with both CSF features on.
   - Vanilla level-up. XP hook off for One-Handed, and for acrobatics as with the hook off. Vanilla training on.
   - The `advance acrobatics 10` of that check logs, once per session, `CSF: the ID of a skill cannot be read where CSF 3.2.0 has it; such a skill gets no learning bonus and no skill XP modifiers, and trains no stats (logged once)`, and for its level-up `CSF skill increase of acrobatics on thread <T>: the ID of the skill advanced cannot be read; trains nothing`; no `outside a hooked Advance call` line.
8. **An unusable Address Library.** The truncated library in place. Failure file:

   ```txt
   library Data/SKSE/Plugins/trials-of-mastery-stats-test-library.bin
   ```

   - `The Address Library cannot be used: Data/SKSE/Plugins/trials-of-mastery-stats-test-library.bin: the file is truncated. The whole module is off this session; the stats in a save are kept unread`. After it, only `Co-save:` lines: no `SKSE message` line and no install line.
   - `load tomg6abase`: `Co-save: no service: kept the STAT record (<n> bytes) unread`. `player.setlevel 4`, `player.advlevel 200`, open the skills menu: the vanilla LevelUp menu. `save tomg6alib`: `Co-save: no service: wrote the kept STAT record back`.
9. **Release DLL.** The failure file of run 3 and the save `tomg6alib` of run 8 in place. The install lines of run 1 without the `Test:` line: the release DLL does not read the file. `load tomg6alib`: `Co-save: read record STAT version 1, format version 1, 1 actors restored, 0 dropped`, so the stats came back. `player.advlevel 500`, open the skills menu: a hooked level-up. No `Test` line.

## Not forced

- **A missing Address Library file.** SKSE 2.3.1 looks for the file at startup. Without it, SKSE does not load the plugins that need it and shows its own box, before any code of this module runs.
- **SKSE without a trampoline interface, or with a full branch pool.** The module uses neither.
- **`UI::GetSingleton()` or an event source that is null, an exception during an install, a write that lands but reads back wrong.** Read in the code only.
- **The IDs of `AddEventSink()` (11141, 68115, 68117) and `UI::GetSingleton()` (400327).** An `id` line can force them, but they go through the same check as run 6's. [G6b.md](G6b.md) forces them for G2's race-change sinks.

## Observed

All nine runs passed on 2026-12-25, 20:10 to 20:37 by the log, on commit f9b6581; only this file has changed since. Skyrim 1.7.104, CSF 3.2.0, the test DLL in runs 1 to 8, the release DLL in run 9. No crash log, no box from a plugin or from SKSE in the screenshots taken, and every run reached `qasmoke`. Unless noted, the install, "off for the session" and failure lines were in the log as listed above. One-Handed's level where no training line gives it, the acrobatics level where CSF training is off, and base Health in runs 6 and 8 come from the console, not from the log.

| Run | Level-up | XP hook, One-Handed | XP hook, acrobatics | Vanilla training | CSF training |
|---|---|---|---|---|---|
| 1 | hooked | on | on | on | on |
| 2 | vanilla | on | off | off | on |
| 3 | hooked | off | off | on | off |
| 4 | hooked | off | off | on | on |
| 5 | vanilla | off | off | on | off |
| 6 | vanilla | off | off | on | off |
| 7 | vanilla | off | as off, no readable ID | on | as off, no readable ID |
| 8 | vanilla | not used | not used | not used | not used |
| 9 | hooked | not used | not used | not used | not used |

- **Hooked level-up**, runs 1, 3 and 4: level 4 to 5, base Health stayed 110, +3 points, 5 pending, DEX `accumulated 5, active 0`.
- **Vanilla level-up**, runs 2, 5, 6 and 7: the vanilla tutorial and menu, Health chosen, base Health 110 to 120. After the save and the load: 2 points pending, DEX `accumulated 3, active 2`.
- **XP hooks.** On: `factor x0`, `0 added`, no level gained. Off: One-Handed 25 to 36 and, in runs 2 to 6, acrobatics 0 to 3 despite the -1 modifiers, without a skill XP line.
- **Vanilla training.** On: 11 event lines and 11 training lines, for One-Handed 26 to 36. Off (run 2): One-Handed also rose from 25 to 36, with neither line.
- **CSF training.** On: acrobatics levels 1, 2 and 3 trained once each. Off (runs 3, 5 and 6): no line that starts with `CSF skill increase` or `CSF Advance`.
- **Run 5:** the far address was free (trampoline at 0x10c17d0000), so the run did check the reach, for G5 and for G6.
- **Run 7:** acrobatics was used twice in one command file (`advance acrobatics 10`, then 30) and ended at level 5. The `(logged once)` warning came once, `cannot be read; trains nothing` once per use, and no `outside a hooked Advance call` line.
- **Run 8:** after the critical line only `Co-save:` lines, with the STAT record (734 bytes) kept unread and written back. Base Health 110 to 120.
- **Run 9:** no `Test` line and no error, `1 actors restored, 0 dropped`. `player.advlevel 500` gave two level-ups, 5 to 7, with 5 and then 8 points pending, so the save's 2 points came back. No advance (neither level is a multiple of 5); base Health stayed 120.

Deviations from the steps:

- **Run 2:** the command file ran when the Fader Menu closed after the load, before `set SkyrimAcrobaticsLevel to 0`, so `show` printed 0 afterwards. The rise is in the log: `level 0 -> 3`. The hint in [Setup](#setup) comes from this.
- **Runs 3 to 7:** where the XP hook was off, one use checked both the XP hook and the training.
