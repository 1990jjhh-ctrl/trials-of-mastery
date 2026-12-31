# G7b in-game check: END breath duration

Steps for the `in-game` and `log` verification of [G7b](../../../../docs/stats/PLAN.md#g7b-end-breath-duration). They run from the main session only ([CLAUDE.md#workflow](../../../../CLAUDE.md#workflow)), in the install of [G4.md](G4.md).

Everything below is a **requirement**: what the code and [ST-11](../../../../docs/stats/PRD.md#73-effects) say must happen. What a run showed goes under [Observed](#observed) only.

## Setup

- **Test DLL and mod folder:** as in [G2.md#setup](G2.md#setup), marker file `trials-of-mastery-stats-test-change.txt` absent throughout.
- **Patch** `g7b-breath.json`, copied into `SKSE/Plugins/trials-of-mastery/data/stats/stats/` for every run. It makes the breath duration 0.05 per point of END above the default base, so that the times are easy to tell apart (the shipped curve is a placeholder and small):

  ```json
  {"END": {"effects": {"BreathDuration": {"curve": {"curve": "linear", "a": 0.05, "b": 0, "S": null, "E": null, "c": null}}}}}
  ```

- **Failure file** `trials-of-mastery-stats-test-fail.txt`: as in [G6a.md#setup](G6a.md#setup).
- **Command file** `trials-of-mastery-stats-test-csf.txt`, written and run as in [G7.md#setup](G7.md#setup), with its commands `modifier END <amount>`, `place` and `npc`. Go on only once the log has the command's `Test command: … set` line, or `… has stats, END modifier …` for `npc`.
- **After every load:** `player.setav healrate 0`, `player.setav staminarate 0`, `player.setav magickarate 0`. No `tgm` and no `tim`: an invulnerable actor does not lose breath.
- **The place:** `coc PilgrimsTrenchExterior`, deep water whose surface is at z −14000. The first cell outdoors brings the Survival Mode prompt, which pauses the game: Right, Return. `player.setav health 1000`, `tcai` off.
  - **Down:** `player.setpos x 83968`, `player.setpos y 116736`, `player.setpos z -14600`.
  - **Up:** `player.setpos z -13900`.

An open console or menu stops the count, so only the seconds in the log lines count, not the clock.

The log is `Documents/My Games/Skyrim Special Edition/SKSE/trials-of-mastery-stats.log`. The test DLL logs, for each actor whose breath falls, `Test breath: <actor>, on thread <T>: ` and then:

- `begins, <L> s left, <factor x<f> or no stats>` at the first frame under water;
- `holds after <t> s, <L> s left, factor x<f>` every 5 s, and `changes after …` with the new factor once it changes;
- `used up after <t> s, factor x<f>` when no breath is left;
- `refilled after <t> s` when the game gives the full breath back.

t is the time the game counted, L what is left. Between two `holds` lines, L falls by the difference of t divided by f. From the frame of `used up` on the player drowns: one `Test damage: no kind, none -> 00000014 …` line per frame, the first right before or after `used up`, not redirected, together 80 per second at a base Health of 1000. Both DLLs log `Breath duration: first actor with stats under water on thread <T>` once per thread.

With the patch and the default base of 10, a full breath of 20 s lasts:

| END modifier | Factor f | Used up after |
|---|---|---|
| 0 | 1 | 20 s |
| +20 | 2 | 40 s |
| −10 | 0.5 | 10 s |
| −20 | 0.1, the floor (0 without it) | 2 s |

Each time may be off by 0.1 s.

**In every run:** no message box from a plugin or from SKSE, no crash log, and the game reaches `qasmoke`.

## Runs

Each run starts the game in `qasmoke` and ends with a stop. Runs 2 to 4 load the save `tomg7bup` of run 1. The bridge deletes its save folder when a run stops, so copy `tomg7bup.ess` and `tomg7bup.skse` out of it before the stop of run 1, and pass them to the later starts with `saves` of `start_run`. If run 1 gets close to 30 minutes, stop, and do its remaining steps in a second start from the same save. The player of that save is at the surface, so the count can begin right after the load, before the way down; the times then count from there.

1. **Install, and the breath of the player and of an NPC.** Test DLL, no failure file.
   - **Install.** `Trampoline near SkyrimSE.exe at 0x…, 0xcd bytes`. After the `Crit chance` lines: `Breath duration: hooked the breath countdown at 37348 + 0x817; installed on thread <T>`. No `has the game's breath this session` line.
   - **Prepare.** `save tomg7bfirst`, `load tomg7bfirst`, so that the player has stats. The rates, then the place as in [Setup](#setup).
   - **At the default base.** Down: `begins, 20.00 s left, factor x1`, `used up after 20.00 s`, and the damage lines begin in the same frame, not earlier. Up: `refilled`.
   - **Above and below it.** Up, command file `modifier END 20`, down: `begins, 20.00 s left, factor x2`, used up after 40 s. Up, `modifier END -10`, down: factor x0.5, 10 s. Up, `modifier END -20`, down: factor x0.1, 2 s. No damage line in an earlier frame than `used up`, and `refilled` at every way up.
   - **A change under water.** Up, `modifier END 0`, down. After about 10 s `modifier END 20`: `changes after <t> s, <L> s left, factor x2` with t + L = 20, then used up after t + 2·L, about 30 s.
   - **A save made under water.** Up, `player.restoreav health 1000`, `save tomg7bup` (END is still at +20). Down, and once a `holds` line shows about 10 s left, `save tomg7bdeep`, `load tomg7bdeep`, the rates: `begins, <L> s left, factor x2` with the L of the save, not 20 and not halved or doubled, then used up after 2·L.
   - **Waterbreathing.** Up, down, after 5 s `player.setav waterbreathing 1`: `refilled`, and no `begins` for 10 s. `player.setav waterbreathing 0`: `begins, 20.00 s left`. `player.setav waterbreathing 1` again for the next step.
   - **An NPC.** The player stays down. Command file `place 0001BCD8 1` gives bandit **C**: `begins, 20.00 s left, no stats`, and between two of its `holds` lines L falls by as much as t rises. Command file `npc <C> 20`: `changes … factor x2`, or `begins … factor x2` if it came up in between; L falls half as fast as t rises. Command file `npc <C> -10`: factor x0.5, twice as fast. If C swims up, `C.moveto player`. Its breath runs out or it comes up; either way it takes no damage. Write down the threads of the player and of C.
   - **An Argonian**, last: up, `player.setav waterbreathing 0`, `player.setrace ArgonianRace`, down: no `begins` for the player in 10 s. As a control, in place, `player.setrace NordRace`: `begins, 20.00 s left` at once, so the game was not paused and the player was under water.
2. **The countdown is not found.** Test DLL. Failure file `site 37348`.
   - `Breath duration: the breath countdown (37348) was not found: it calls 39351 0 times, not once; every actor has the game's breath this session`. The other install lines are those of run 1.
   - `load tomg7bup`, the rates, down: the first `no kind` damage line comes about 20 s after it, not 40, although END is at +20. No `Test breath` and no `first actor with stats under water` line.
3. **Release DLL.** The failure file of run 2 in place, which the release DLL does not read.
   - `Trampoline near SkyrimSE.exe at 0x…, 0xbf bytes`, the `Breath duration` install line of run 1, and no `Test` line.
   - `load tomg7bup`, the rates, `player.getav health`, down. After about 30 s `player.getav health` is unchanged; after about 45 s it is lower.
   - The log has one `first actor with stats under water` line per thread, and nothing more per frame.
4. **The actor is not in r14.** Test DLL. Failure file `site 39351`, which hides the bytes before the call but not the call.
   - `Breath duration: the breath countdown (37348) does not take the process of an actor in r14: the bytes before the call occur 0 times, not once; every actor has the game's breath this session`. The other install lines are those of run 1.
   - `load tomg7bup`, the rates, down: as in run 2, the first `no kind` damage line comes about 20 s after the count begins, with no `Test breath` and no `first actor with stats under water` line.

## Manual checks

For the user, by hand, with the test DLL, `g7b-breath.json` and any save:

- **Swimming.** Swim under water until drowning starts, once with `modifier END -10` and once with `modifier END 20`: the breath lasts as in the table.

## Not forced

- **A missing ID, a write that fails, and no room in the trampoline.** `id 39351` and `write 37348 817` work in the failure file. They lead to the same `every actor has the game's breath this session` line; the checks themselves are those of [G6a.md](G6a.md) and [G7.md](G7.md).
- **Skyrim 1.6.x.** Not installed.

## Observed

Runs 1 to 3 passed on 2026-12-27, 02:31 to 02:43 by the log, on the code of e938162; the commit after it only adds this file. Skyrim 1.7.104, the test DLL in runs 1 and 2, the release DLL in run 3. No crash log and no message box from a plugin seen. The install and error lines were the required ones, with 0xbf bytes in runs 1 and 2 and 0xb1 in run 3: that build did not yet have the hook of [G7a](G7a.md). Values marked *console* were read in the console, and those marked *waits* come from the time between commands; the others are from the log.

**Run 1.** The player:

| Step | Factor | Used up after | Required |
|---|---|---|---|
| Default base | 1 | 20.00 s | 20 s |
| END +20 | 2 | 39.99 s | 40 s |
| END −10 | 0.5 | 10.01 s | 10 s |
| END −20 | 0.1 | 2.01 s | 2 s |
| END 0, then +20 after 10.84 s with 9.17 s left | 1, then 2 | 29.17 s | 29.18 s |
| Loaded under water with 9.57 s left, END +20 | 2 | 19.12 s | 19.14 s |

- **Drowning:** in all six, the first damage line has the time stamp of `used up` and none is earlier; 1.33 to 1.35 per frame, not redirected. `refilled` came at every way up.
- **Save under water:** the last line before the save has 9.94 s left; the save was written 0.9 s later, at factor 2, so about 9.5 s were left. The load gave 9.57 s.
- **Waterbreathing:** `refilled` after 5.73 s, then no `begins` for 17 s; back at 0, `begins, 20.00 s left`. The bandit was placed during that wait.
- **NPC,** bandit FF000FBF. Without stats: 14.95 s left after 5.05 s, 9.93 s after 10.07 s. END +20: `changes after 12.04 s, 7.97 s left, factor x2`, 5.45 s left after 17.07 s; it came up after 21.82 s. END −10: 9.99 s left after 5.01 s, used up after 10.01 s. No damage line for it, also not in the 3 s it then stayed without breath. It swam up by itself and was brought down with `moveto`.
- **Threads:** the player on 392, which receives the SKSE load messages, the bandit on 432, 436, 440 and 444.
- **Argonian:** no `begins` in about 11 s (*waits*) at the depth of the other dives. After `setrace NordRace` in place, `begins, 20.00 s left` came 3 ms after the race switch.

**Run 2.** The save of run 1 was gone with the bridge's save folder, so `tomg7bup` was made again here, with END +20 and above the water, and passed to run 3. After its load, the first damage line came about 19.9 s after going down (*waits* for the way down, the log for the damage). No `Test breath` and no `first actor with stats under water` line.

**Run 3.** Health 1000 before the dive and after about 32 s under water, 743.02 about 11 s later (*console*, *waits*). That fits drowning from about 40 s on at 80 per second; the release DLL logs no time for it. One `first actor with stats under water` line, on thread 376, 0.7 s after the load and so before the dive that was timed; the dive itself added no line. Only the player was under water. No `Test` line.

**Read in the code of 1.7.104, not seen by itself:** the game lets the player drown when the seconds left minus the frame's time are below 0, whatever the hook wrote. So above factor 1, where the stored seconds only creep towards 0 at the end, the damage still starts on time, as the table shows for factor 2.

### Observed with the check of the register

The check that run 4 forces to fail came after the runs above. With it, on the code of d6f6e74, the install and one dive of run 1, and run 4, passed on 2026-12-31, 18:22 to 18:27 by the log. Skyrim 1.7.104, the test DLL. 0xcd bytes in both, since the trampoline now also holds the hook of [G7a](G7a.md). No crash log and no message box seen. The other steps of run 1, and runs 2 and 3, were not repeated.

**Run 1, the install and one dive.** Every hook installed, the breath hook at 37348 + 0x817, with no error line. After the load of `tomg7bup`, `begins, 20.00 s left, factor x2` came 0.8 s after the load and about 9 s before the way down (*waits*). `used up after 39.98 s, factor x2`; the first damage line has its time stamp and none is earlier.

**Run 4.** The required error line, the only one in the log; the other hooks installed, the fall damage after it included. The first damage line came 20.8 s after the load of `tomg7bup` and about 20 s after going down (*waits*), although END was at +20. No `Test breath` and no `first actor with stats under water` line.
