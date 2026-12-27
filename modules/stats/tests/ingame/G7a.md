# G7a in-game check: END fall damage mitigation

Steps for the `in-game` and `log` verification of [G7a](../../../../docs/stats/PLAN.md#g7a-end-fall-damage-mitigation). They run from the main session only ([CLAUDE.md#workflow](../../../../CLAUDE.md#workflow)), in the install of [G4.md](G4.md), which includes skyrim-acrobatics-ng.

Everything below is a **requirement**: what the code and [ST-11](../../../../docs/stats/PRD.md#73-effects) say must happen. What a run showed goes under [Observed](#observed) only. The damage numbers in brackets come from the [S10 result](../../../../docs/stats/PLAN.md#s10-result); they vary a little with the height, and the rule below decides.

## Setup

- **Test DLL and mod folder:** as in [G2.md#setup](G2.md#setup), marker file `trials-of-mastery-stats-test-change.txt` absent throughout.
- **Patch** `g7a-fall.json`, copied into `SKSE/Plugins/trials-of-mastery/data/stats/stats/` for every run. It makes the mitigation 0.05 per point of END above the default base, and removes END's part in the Health recovery, so that Health only changes by damage:

  ```json
  {"END": {"effects": {
    "FallDamageMitigation": {"curve": {"curve": "linear", "a": 0.05, "b": 0, "S": null, "E": null, "c": null}},
    "HealthRecovery": null
  }}}
  ```

- **Failure file** `trials-of-mastery-stats-test-fail.txt`: as in [G6a.md#setup](G6a.md#setup).
- **Command file** `trials-of-mastery-stats-test-csf.txt`, with `modifier`, `place`, `npc` and `difficulty`: as in [G7.md#setup](G7.md#setup). A command counts from its `Test command: …` line on; wait for that line before the fall.
- **After every load:** the three rates to 0, as in [G7.md#setup](G7.md#setup).
- No `tgm` and no `tim`: an invulnerable actor takes no fall damage.
- **A fall of the player:** `player.getpos z` once on the floor gives Z; `player.setpos z <Z + 1000>` for each fall.
- **A fall of an NPC:** `setpos` alone does not drop one: with `tcai` off it hangs in the air, with it on it is back on the floor at once. With `tcai` on: `tcl`, `player.setpos z <Z + 1000>`, `<NPC>.moveto player`, `tcl`. The player falls with it.

The log is `Documents/My Games/Skyrim Special Edition/SKSE/trials-of-mastery-stats.log`. For each fall that does damage the test DLL logs two lines, on the same thread:

- `Test fall: <actor>, on thread <T>: <F> from the formula, <P> after the perks, mitigation <m>, x<k> -> <R> damage; Health <H>`, with the Health before the fall. Without stats, `no stats` stands in place of the mitigation and k, and R is P;
- `Test damage: no kind, none -> <actor>, on thread <T>: <D> damage, not redirected, <D> to Health; left: Health <L>, …` ([G7.md#setup](G7.md#setup)).

Every fall must have k = max(0, 1 − m), R = P · k, D = R on Adept, and L = H − D, up to float rounding. With the patch, m is 0.05 per point of the END modifier. A short second landing right after a fall does no damage and has no line. Both DLLs log `Fall damage: first fall of an actor with stats on thread <T>`, once per thread.

**In every run:** no message box from a plugin or from SKSE, no crash log, and the game reaches `qasmoke`.

## Runs

Each run starts the game in `qasmoke` and ends with a stop. Runs 2 and 3 load the save `tomg7aready` of run 1. The bridge deletes its save folder when a run stops, so copy `tomg7aready.ess` and `tomg7aready.skse` out of it during run 1, and pass both to `start_run` of runs 2 and 3 as `saves`.

1. **Install and mitigation.** Test DLL, no failure file.
   - **Install.** `Trampoline near SkyrimSE.exe at 0x…, 0xcd bytes`. After the `Crit chance` lines of [G8.md](G8.md), run 1, and the `Breath duration` line of [G7b.md](G7b.md), run 1: `Fall damage: hooked the perk entry call for the damage at 38273 + 0xac; installed on thread <T>`.
   - **Default base.** `save tomg7afirst`, `load tomg7afirst`, so that the player has stats; the rates to 0; `player.setav health 1000`. A fall: `mitigation 0, x1`, and F = P = R = D (100.2). Write down the threads of this and all later falls.
   - **Mitigated.** Command file `modifier END 10`. A fall: `mitigation 0.5, x0.5`, R half of P (50.1). `save tomg7aready`, and copy its two files out ([Runs](#runs)).
   - **Below the default base.** Command file `modifier END -4`. A fall: `mitigation -0.2, x1.2`, R 1.2 times P (120.2).
   - **More than all of it.** Command file `modifier END 30`. A fall: `mitigation 1.5, x0`, R 0. Health does not change; a `Test damage` line, if there is one, has 0 damage.
   - **Difficulty.** Command file, two lines: `modifier END 10`, `difficulty player 5` (Legendary). A fall: D = R, not raised. Command file `difficulty player 0` (Novice). A fall: D is half of R (R 50, D 25). Command file `difficulty player 2`.
   - **Cushioned.** `player.additem <ID> 1` and `player.equipitem <ID>` for 00012E49, 00012E4B, 00012E46 and 00012E4D (iron armor, boots, gauntlets, helmet), `player.addperk 000BCD2B`. A fall: P is half of F, R half of P. `player.removeperk 000BCD2B`, `player.unequipall`.
   - **skyrim-acrobatics-ng.** `help "Safe Fall" 4 perk` gives the perk's ID, xx000801. `set SkyrimAcrobaticsLevel to 15`, `player.addperk <Safe Fall>`. A fall from the same height: F is lower (24.1), since Safe Fall shortens the distance, and R is half of it (12.1). `player.removeperk <Safe Fall>`, `set SkyrimAcrobaticsLevel to 0`.
   - **NPCs.** `tcai` off. Command file `place 0001BCD8 2`: the bandits are **A** and **B**. Command file `npc <A> 10`. `A.setav health 100000`, `B.setav health 100000`. Drop both at once ([Setup](#setup)); for this `tcai` on. A: `mitigation 0.5, x0.5`. B: `no stats`, R = P. Command file `npc <A> -4`, and again: A `mitigation -0.2, x1.2`. `tcai` off. Command file `npc <A> 10`.
   - **Ragdoll.** `A.setpos z <Z + 1000>` and at once `player.pushactoraway <A> 5`. When A gets up: one `Test fall` line for A, `mitigation 0.5, x0.5`, R half of P (1599 and 799), and D = R. The line does not name the ragdoll; F does, since its free height is a quarter: a landing from there gives about 750.
   - **A lethal fall**, last. `player.restoreav health 1000`, `player.setav health 30`, a fall at END +10: R is more than 30, L is below 0, and the player dies (`player.getdead` 1). The game then loads the last save by itself.
2. **The call is not found.** Test DLL. Failure file `site 38273`.
   - `Fall damage: the perk entry call for the damage (38273) was not found: the bytes before the call occur 0 times, not once; falls keep the game's damage this session`. The `Damage redirection`, `Crit chance` and `Breath duration` lines are those of run 1.
   - `load tomg7aready`, the rates to 0, `player.setav health 1000`, `player.restoreav health 1000`. A fall: no `Test fall` line, and D is the full damage (100.2), although END is at +10.
3. **Release DLL.** The failure file of run 2 in place, which the release DLL does not read.
   - `Trampoline near SkyrimSE.exe at 0x…, 0xbf bytes`, the `Fall damage: hooked` line of run 1, and no `Test` line.
   - `load tomg7aready`, the rates to 0, `player.setav health 1000`, `player.restoreav health 1000`. Three falls, `player.getav health` after each: it falls by about 50 each time.
   - The log has one `Fall damage: first fall …` line per thread, and nothing more per fall.

## Manual checks

For the user, by hand, with the test DLL, `g7a-fall.json` and any save, at END +10:

- **A real jump** from a height that hurts, such as a roof or a cliff: a `Test fall` line with `x0.5`, and Health falls by R.

## Not forced

- **A missing ID, a failed write, no trampoline memory.** `id 38273`, `write 38273 ac` and `trampoline SkyrimSE.exe none` work in the failure file; the checks are those of [G6a.md](G6a.md) and [G7.md](G7.md), run 2, through the same functions.
- **A mitigation that is not finite.** The unit tests cover the factor; the hook logs it once per session.
- **A mitigated damage too large for a float.** The damage then stays as the perks made it (`scaled()` in [FallDamage.cpp](../../plugin/src/FallDamage.cpp)). It needs a mitigation in the range of -10^36, which no unit test and no run covers.
- **A ragdoll on another difficulty.** It takes the normal difficulty, read in S10, which is the game's own part after the hook.
- **Skyrim 1.6.x.** Not installed.

## Observed

All three runs passed on 2026-12-27, 02:45 to 02:51 by the log, on commit 88c7d85, before the branch was rebased onto [G7b](G7b.md). That build had no breath duration, so its trampoline was 31 bytes smaller: 0xae in runs 1 and 2, 0xa0 in run 3, and the log had no `Breath duration` line. The code of the fall damage has not changed since. The build with both was run [afterwards](#observed-with-g7b). Skyrim 1.7.104, the test DLL in runs 1 and 2, the release DLL in run 3. No crash log, and no message box from a plugin was seen. Apart from that, the install and error lines were the required ones. Values marked *console* were read in the console; the others are from the log.

**Run 1.** All 15 falls fit the rule (checked by script). A was FF000F6E, B FF000F6F.

| Step | Formula | After the perks | Mitigation | Mitigated | To Health |
|---|---|---|---|---|---|
| Default base | 100.07 | 100.07 | 0 | 100.07 | 100.07 |
| END +10 | 99.94 | 99.94 | 0.5 | 49.97 | 49.97 |
| END -4 | 97.80 | 97.80 | -0.2 | 117.36 | 117.36 |
| END +30 | 99.94 | 99.94 | 1.5 | 0 | none, no `Test damage` line |
| Legendary, END +10 | 100.07 | 100.07 | 0.5 | 50.04 | 50.04 |
| Novice, END +10 | 100.07 | 100.07 | 0.5 | 50.04 | 25.02 |
| Cushioned, END +10 | 100.07 | 50.03 | 0.5 | 25.02 | 25.02 |
| Safe Fall, END +10 | 23.96 | 23.96 | 0.5 | 11.98 | 11.98 |
| A, END +10 | 190.20 | 190.20 | 0.5 | 95.10 | 95.10 |
| B, no stats | 212.80 | 212.80 | none | 212.80 | 212.80 |
| A, END -4 | 183.16 | 183.16 | -0.2 | 219.79 | 219.79 |
| A, ragdoll, END +10 | 1601.44 | 1601.44 | 0.5 | 800.72 | 800.72 |
| Lethal, END +10 | 131.78 | 131.78 | 0.5 | 65.89 | 65.89 |

The other two falls are the player's own while dropping the bandits, both at x0.5.

- **END +30:** Health stayed at 732.60: the next fall began with it.
- **Lethal fall:** Health 30 to -35.89, `getdead` 1 (*console*), and a screenshot shows the player dead on the floor. The formula gave 131.78 instead of about 100; the cause was not looked into. The combat AI had just been turned off, and the bandits had been hitting the player before.
- **Threads:** 428, 432, 436 and 440. None ran on 376, the thread of `kPostLoad`.
- **Ragdoll:** the log does not name the path. That this fall took it follows from the formula: as a ragdoll, 1601.44 is a fall of about 988, for which a landing gives about 717, less than half. As a landing it would be a fall of about 1325, more than the 1000 A was lifted.

**Run 2.** `Fall damage: the perk entry call for the damage (38273) was not found: the bytes before the call occur 0 times, not once; …`, with the `Damage redirection` and `Crit chance` lines of run 1. After the load END had its +10; the fall did 99.94, all to Health, and there was no `Test fall` line.

**Run 3.** Health 1000, 949.97, 899.93 and 850.47 after the three falls (*console*). Two `first fall` lines, on 428 and 432, so the third fall ran on one of these two.

**Read, not seen:** that a ragdoll takes the normal difficulty ([S10 result](../../../../docs/stats/PLAN.md#s10-result)); the ragdoll above was on Adept.

### Observed with G7b

Two shorter runs of the build with both hooks passed on 2026-12-27, 16:04 to 16:10 by the log, on commit 9ac22f9; since then only this file changed. Skyrim 1.7.104, the test DLL in the first run, the release DLL in the second. The patch made both effects 0.05 per point of END. No crash log, and no message box from a plugin was seen. The only warning or error line was the test build's notice.

- **Install:** 0xcd bytes for the test DLL and 0xbf for the release DLL; the `Breath duration` and `Fall damage` lines followed the `Crit chance` lines in this order.
- **Falls, test DLL:** at END +10, 99.94 became 49.97 (x0.5), Health 1000 to 950.03; at END 0, 100.07 stayed (x1).
- **Dive, test DLL,** at END +10: `begins, 20.00 s left, factor x1.5`, used up after 29.99 s. The first drowning damage has the time stamp of `used up` and none is earlier, and there was no `Test fall` line.
- **Release DLL:** a fall at END +10 took Health from 1000 to 949.97 (*console*). In the save `tomg7bup` of [G7b.md](G7b.md), at END +20, Health was still 1000 after about 30 s under water and 728.43 about 13 s later (*console*).
- **Not repeated with both hooks:** a negative mitigation and one above 1, the perks, the difficulties, the NPCs, the ragdoll, the lethal fall and the hidden call.
