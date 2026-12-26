# G6b in-game check: unchecked lookups of G1 to G3 are only logged

Steps for the `in-game` and `log` verification of [G6b](../../../../docs/stats/PLAN.md#g6b-unchecked-lookups-of-g1-to-g3-are-only-logged). They run from the main session only ([CLAUDE.md#workflow](../../../../CLAUDE.md#workflow)), in the install of [G4.md](G4.md).

Everything below is a **requirement**: what the code, [PRD §8](../../../../docs/stats/PRD.md#8-constraints) and [ST-3](../../../../docs/stats/PRD.md#71-stats) say must happen. What a run showed goes under [Observed](#observed) only.

## Setup

- **Test DLL, mod folder, failure file and marker file:** as in [G6a.md#setup](G6a.md#setup). In the failure file, `id <ID>` makes the plugin's own checks miss that ID. The game's library still has it, so without its check a lookup would succeed here instead of ending the game: a run shows that the check is there and what is off, not the message box it avoids.
- **Raise One-Handed:** `player.setlevel 50`, `player.setav onehanded 25`, `player.advskill onehanded 3000`: One-Handed goes from 25 to at least 36. It reached 37 in the saves made after the raise of run 2, so the number of training lines varies with it. No run needs the command file.
- **Loading:** go on only once the log has the `Co-save: loading` line of that load. The game refuses a load while it is not ready, and the steps would then run on the start character.
- Write down `player.getav CarryWeight` and `player.getav Health` after each load, and `player.getav CarryWeight` after each raise.

**In every run:** no message box from a plugin or from SKSE, no crash log, and the game reaches `qasmoke`.

## Runs

Each run starts the game in `qasmoke` and ends with a stop. Saves made in one run are passed to the later ones. A repeat needs only the runs it is about, and the runs whose saves they load.

1. **Normal install.** Test DLL, no failure file, marker file present.
   - At plugin load: `Trampoline near SkyrimSE.exe at 0x…, 0x38 bytes`. Then the install lines of [G6a.md](G6a.md), run 1, and no line with `the Address Library has no ID`.
   - `save tomg6bfirst`, `load tomg6bfirst` (this load sets the test change), `save tomg6bbase`. Remove the marker file. The log has `AvDelta test change: actor 00000014 CarryWeight +6 applied on thread <T>, permanent modifier 0 -> 6`, and Health `0 -> 20`. Note the values as **C** (CarryWeight) and **H** (Health).
   - Raise One-Handed: one training line per level; the AvDeltas of CarryWeight are applied with `permanent modifier <a> -> <b>`, together +4, so CarryWeight is C + 4.
   - `player.setrace ElderRace`: `race switch: actor 00000014 is of race ElderRace`. `player.setrace NordRace` (or the race of the `Test` lines): the same with that race.
2. **The player and other characters cannot be looked up.** Failure file:

   ```txt
   id 403521
   id 400507
   id 400517
   id 68233
   id 68239
   ```

   - `Characters or their actor values cannot be looked up: the Address Library has no ID 403521, 400507, 400517, 68233, 68239. The whole module is off this session; the stats in a save are kept unread`. After it, only `Co-save:` lines: no `Trampoline` line, no `SKSE message` line and no install line.
   - `load tomg6bbase`: `Co-save: no service: kept the STAT record (<n> bytes) unread`. CarryWeight C, Health H.
   - Raise One-Handed: no training line; CarryWeight stays C.
   - `save tomg6boff`: `Co-save: no service: wrote the kept STAT record back`.
3. **No data handler; no event sinks.** Failure file:

   ```txt
   id 400269
   id 11141
   id 68115
   id 68117
   ```

   - `No data handler: the Address Library has no ID 400269; the configuration is not loaded and there is no stats service this session`. No `Stats service built` line.
   - `Race changes: the Address Library has no ID 11141, 68115, 68117; they are not followed this session`.
   - `No stats service on thread <T>: the vanilla LevelUp menu is not replaced; …`, and `Skill training: the Address Library has no ID 11141, 68115, 68117; vanilla skills train no stats this session`. The level-up diagnostics name the same three IDs.
   - `load tomg6boff`, the save of run 2: `Co-save: no service: kept the STAT record (<n> bytes) unread`, with n as in run 2. CarryWeight C, Health H.
   - `player.setrace ElderRace`: no line that starts with `race switch`. `player.setrace NordRace` back.
   - `save tomg6bnodata`: `Co-save: no service: wrote the kept STAT record back`.
4. **No race switch events; a write at an ID that does not exist.** Failure file:

   ```txt
   id 14298
   write 99999999 0
   ```

   - `Race changes: the Address Library has no ID 14298; they are not followed this session`.
   - `Test: no write to fail at 99999999 + 0x0: the Address Library has no such ID`, once.
   - The other install lines of run 1: level-ups, vanilla and CSF training, and both XP hooks are on.
   - `load tomg6bnodata`, the save of run 3: `Co-save: read record STAT version 1, format version 1, 1 actors restored, 0 dropped`, and the `Test after the load` lines of run 1: runs 2 and 3 kept the stats. CarryWeight C, Health H.
   - Raise One-Handed: two training lines with `2 AvDeltas`, and `AvDelta skill increase: actor 00000014 CarryWeight +2 applied on thread <T>, permanent modifier <a> -> <b>` twice, 6 -> 8 and 8 -> 10. CarryWeight C + 4. The last `contributions [...]` line has CarryWeight 10.
   - `player.setrace ElderRace`: no line that starts with `race switch`.
5. **No permanent modifiers for the log; no UI.** Failure file:

   ```txt
   id 38469
   id 400327
   ```

   - `AvDeltas: the Address Library has no ID 38469; they are applied, but the log does not show the permanent modifiers`.
   - `Race changes: the Address Library has no ID 400327; they are not followed this session`. The level-up hook and the menu diagnostics are off with the same ID, as in [G6a.md](G6a.md).
   - `load tomg6bbase`, raise One-Handed: `AvDelta skill increase: actor 00000014 CarryWeight +2 applied on thread <T>, permanent modifier unread -> unread`, twice; CarryWeight C + 4.
   - `player.setrace ElderRace`: no line that starts with `race switch`, although only the UI is missing: the two sinks are registered together or not at all.
6. **Release DLL.** The failure file of run 2 in place. The `Trampoline` line and the install lines of run 1, without a `Test` line: the release DLL does not read the file. `load tomg6boff`: `1 actors restored, 0 dropped`; CarryWeight C, Health H. Raise One-Handed: CarryWeight C + 4.
7. **No actor values by name.** Test DLL. Failure file:

   ```txt
   id 27203
   ```

   - `Characters or their actor values cannot be looked up: the Address Library has no ID 27203. The whole module is off this session; the stats in a save are kept unread`: this ID is enough alone. After it, only `Co-save:` lines, as in run 2.
   - `load tomg6bbase`: `Co-save: no service: kept the STAT record (<n> bytes) unread`. CarryWeight C, Health H.
   - Raise One-Handed: no training line; CarryWeight stays C.
   - `save tomg6bnames`: `Co-save: no service: wrote the kept STAT record back`.

## Not forced

- **The message box and the end of the game** that a really missing ID would give: see [Setup](#setup).
- **A null data handler, script event holder or UI, although its ID is there.** Read in the code only.
- **An exception at plugin load or in an SKSE message**, such as when memory runs out. Read in the code only.
- **A new game** (`kNewGame`) with race changes not followed: the bridge cannot start one. The player then keeps the race it had at `kNewGame` until the next load, which reads the race from the game.
- **Skyrim 1.6.x.** Every Address Library file from 1.6.317 to 1.7.104 has all the IDs above; the game was not run on those versions.

## Observed

All seven runs passed on 2026-12-26, 02:18 to 02:30 by the log, on commit ea87a2c; only this file has changed since. Skyrim 1.7.104, CSF 3.2.0, the test DLL in runs 1 to 5 and 7, the release DLL in run 6. No crash log, and every run reached `qasmoke`. The lines listed above were in the logs. The CarryWeight and Health values, and One-Handed's level where no training line gives it, come from the console. C was 331 and H 130, after every load.

| Run | One-Handed after the raise | Training lines | CarryWeight after the raise | Race changes |
|---|---|---|---|---|
| 1 | 36 | 11 | 335 | followed |
| 2 | 36 | none | 331 | not tried |
| 3 | not raised | not raised | not raised | not followed |
| 4 | 37 | 12 | 335 | not followed |
| 5 | 36 | 11 | 335 | not followed |
| 6 | 37 | 12 | 335 | not tried |
| 7 | 36 | none | 331 | not tried |

- **Runs 2, 3 and 7:** the STAT record (734 bytes) was kept unread and written back. In the co-save files of `tomg6boff`, `tomg6bnodata` and `tomg6bnames` it is identical to the one of `tomg6bbase` (compared outside the game, not in the steps).
- **Runs 3, 4 and 5:** after `player.setrace ElderRace`, `player.getisrace ElderRace` gave 1, without a `race switch` line.
- **Runs 4 and 6:** the install lines are those of run 1, apart from the forced failures in run 4 and the missing `Test` lines in run 6. In run 4, so are the `Test after the load` lines.
- **Run 3** also logged `CSF: the Address Library has no ID 11141, 68115, 68117; CSF skills train no stats this session`, which the steps do not list. The later line `CSF: hooked 5 calls of Skill::Advance (4 uses, 1 grant); the SkillIncreaseEvent sink is not registered yet` reads as if the sink could still come.

**Why ID 27203 turns the module off:** an earlier version, 4f2bb77, only skipped the AvDeltas without it. In its run 4, the save then held a CarryWeight contribution of 10 while the game had 6, and the next load did not make up for the difference.
