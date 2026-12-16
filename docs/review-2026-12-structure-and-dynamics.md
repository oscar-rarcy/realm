# Review, December 2026: code structure and game dynamics

Written after finishing the half-landed weather work (commit 43e69c9).
It has two parts:
- **Structure:** what's solid, what was fixed, and what to refactor next.
- **Dynamics:** what 56 all-AI matches show, and proposals.

---

## Part 1: Code structure

### Verdict

The architecture is sound for a 15.6k-line game. Each file owns one
concern. Everything enters the sim through one command funnel. Lockstep
determinism powers saves, replays and multiplayer from a single property.
The headless harnesses (`--verify`, `--test-*`) are unusually good for a
hobby project. Performance isn't a concern: an 8-player 20k-tick match
simulates in 11 s, about 0.6 ms per tick against an 80 ms budget.

The weak spots are where correctness relies on **manual discipline**: lists
of fields kept in step by hand, and sim code that writes UI text and must
remember to check the seat. Every bug found this session was in one of
those two places.

### Fixed this session

| Problem | Effect | Fix |
|---|---|---|
| `weather.cpp` referenced by Makefile/realm.h but never written | tree didn't build | written (fronts, forecast, wind, fire, floods, drought, firewood) |
| `tickAnimals` used a process-lifetime `static int atick` | **save/load never round-tripped** (pre-existing); a 2nd match in one session ran animals on a different clock, a latent MP desync | uses `g.tick` |
| AI region cache keyed only on `g.tick` | stale regions after load or a new match at the same tick | `aiResetCaches()` from reset + load |
| 4 messages gated on seat `0`, not `g.localPlayer` | wrong player told about starvation/frostbite/conversion/capture in MP | fixed |
| `simStateHash` ignored terrain + weather | a terrain-only desync couldn't be detected | terrain digest + weather scalars hashed |
| CI ran only determinism + raid; macOS/Windows red since SDL2 → sdl2-compat | regressions in sow/save invisible; no SDL builds | all pipelines on all OSes, cross-platform hash job, sdl2-config fallback, Windows on UCRT64 |
| no save/load test | the static-counter bug went unnoticed | `--test-save` in `make check` + CI |
| Windows `rename()` won't replace an existing file | **every save to a used slot failed on Windows** | `replaceFile()` swaps via a `.bak` |
| macOS and Linux/Windows computed **different matches from the same seed** (found by the new cross-platform CI job) | Mac-vs-PC multiplayer would desync | three sim sorts made total orders (libc++ and libstdc++ order ties differently); mapgen rolls taken out of call arguments (clang evaluates args left-to-right, GCC right-to-left); libm `sinf`/`cosf` replaced by `detSin`/`detCos`; `-ffp-contract=off` |

### Next refactors, ranked by bugs prevented per hour

**S1. One field list per struct, not four.** Every saved/hashed field is
named in `saveGame`, `loadGame`, `simStateHash`, and usually
`resetMatchState`. Missing one is silent until a desync. Fix: give
`Entity`, `Player` and the Game sim scalars one `template<class V> void
visit(V& v)` that lists each field once. The writer, reader and hasher are
then three tiny visitors. `--test-save` and `make check` cover the change.
About a day of work; needs a `SAVE_VERSION` bump.

**S2. Sim code shouldn't write UI text.** The sim files call `setStatus`
114 times and check `g.localPlayer` 69 times. This session found four
checks that tested seat 0 instead. Fix: `notify(int owner, msg)` (or an
event queue `{tick, owner, kind, text}`). The sim emits events for an
owner; the UI decides what this seat sees. That removes the bug class and
gives each player in MP their own event log. The conversion is mechanical,
one file at a time.

**S3. Split `Game` into sim state and UI state.** About half of `Game`'s
fields are presentation (cursor, selection, chat, overlay geometry, status
text), each with a hand-written "not saved/hashed" comment. A nested
`Game::Ui ui;` makes the boundary structural; save and hash then can't
include UI state by accident. Do it after S1, since the visitor makes the
boundary explicit anyway.

**S4. Break up the five giant functions.** `handleInput` is 1006 lines,
`tickEntity` 921, `renderUI` 829, `hostLobby` 747 and `applyCommand` 443.
All have natural seams:
- `tickEntity`: one function per `EntityState`.
- `handleInput`: one per `GameMode`.
- `applyCommand`: one per `CmdType`.

Pure moves with no behaviour change, so `make check` verifies them.

**S5. Finish getting floats out of the sim.** The trig is now
deterministic (`detSin`), but the day and season clocks still accumulate
floats (`g.dayPhase += 1/1500`). Basic IEEE operations are reproducible
with `-ffp-contract=off`, so this is safe today. An integer tick-of-day
would remove the whole class, keeping float brightness for rendering
only. The cross-platform CI job now guards against regressions.

**S6. `realm.h` includes ncurses.** The sim can't compile without a curses
backend, and every header edit rebuilds everything. Splitting a curses-free
`sim.h` from the UI declarations would allow a headless test/server build.
Low priority.

**S7. Pick one canonical line.** `sdl-frontend` is 93 commits ahead of
`origin/main` (Edward's src/ rewrite); main has 63 commits not on
`sdl-frontend`. The port to main (`~/realm-port`) stopped after one PR
(#4) in June. All real development since has been flat. Recommendation:
declare `sdl-frontend` canonical, make it the default branch, and archive
the rewrite on a branch. Until then, contributors and CI badges point at
code nobody develops.

Smaller items: `notes.rtf` and `realm-config.txt` are tracked. The
`--verify` `held=` field shows only seats 1–4. AI spearman production
checks `food >= 20`, but spearmen cost no food.

---

## Part 2: Game dynamics

### Method

56 all-AI matches (`REALM_VERIFY_ALLAI=1 ./realm --verify SEED 36000 N
-1 -1`): 24 duels, 24 four-player and 8 eight-player games. Random climate
and layout, Normal difficulty, capped at 3 game-years (48 min). These
numbers come from AI play; a human defends and expands differently.
Treat them as a proxy for pacing and balance, and confirm by playtest.

### Findings

**F1. Most matches end before the seasonal arc plays out.** A year is
16 min; the harvest is at 8–10 min and winter starts at 12 min.

| | duel | 4-player | 8-player |
|---|---|---|---|
| matches resolved | 24/24 | 20/24 | 6/8 |
| median match length | **6.9 min** | 10.7 min | 27.3 min |
| first elimination (median) | 6.7 min | **3.9 min** | **2.3 min** |
| seats eliminated in year 1 | 18/48 | 56/96 | 45/64 |
| …while still in the Hamlet era | 5 | 20 | 27 |

The AI grace period is 3 min on Normal, and 4-player games lose their
first seat about 1 min after it ends. The systems that make Realm
distinctive (autumn harvest, winter hunger, frostbite, frozen rivers,
firewood, spring mud) mostly arrive after the match is decided.

**F2. Gold is the only real constraint; wood piles up.** Duel survivors
finish with a median of **8.9k wood** but only 497 gold. Almost every unit
costs gold plus food; wood buys only buildings. The AI already has to sell
wood at the market just to keep training.

**F3. Spearmen are the best buy in the game; crossbows can't do their
job.** Below is a cost-normalised melee model (Lanchester square,
HP × DPS ÷ cost², using the real damage table and food costs). It
ignores range, morale, charges and formations. A value above 1 means the
row beats the column for equal spend.

| | Militia | Archer | Knight | Spear | Xbow | Hussar |
|---|---|---|---|---|---|---|
| **Spearman** | 1.01 | 3.09 | **7.76** | 1.00 | **16.5** | 4.74 |
| **Crossbow** | 0.14 | 0.88 | **0.38** | 0.06 | 1.00 | 0.22 |

At 40 gold with no food cost, the spearman breaks even with militia and
beats everything else. The crossbowman (70g + 30w + 20f, cooldown 12)
loses to the knight 2.6:1 for equal spend, even though it's billed as
"the knight answer". Its 4-tile range buys under one free volley before a
knight (move cooldown 2) closes.

**F4. Builder AIs win duels.** Builder 13/19, Warlord 5/11, Raider 6/18.
In 4-player games no persona stands out (Raider 8/31, Warlord 6/27,
Builder 6/38). The duel samples are small, so treat this as a direction,
not a verdict.

**F5. Marcher Lords look weakest.** They won 4/13 duels and 3/23
four-player seats. Hillfolk won 10/18 and 10/34. Small samples again.
(The civ roll itself is uniform across 20,000 seeds; I checked.)

**F6. Sacred-site domination does its job in bigger games.** It decided
3/24 duels, 6/20 four-player games and 3/6 eight-player games. That's an
alternative to grinding the last keep exactly where grinding is worst.

**F7. Weather is flavour, not the decider.** A typical match sees 0–7
fires and loses 0–1 buildings to them. Arid droughts are the outlier: one
steppe match had 73 fires and lost 6 buildings. Each mechanic fires in
the climates it should: sandstorms only on arid maps, blizzards on cold
maps or in brutal winters, floods mostly on damp ones.

### Proposals, in priority order

**P1. Let the year happen (pacing).** This matters most, because the
seasons are the game's identity. Do one or both of these:
- **Start the campaign in late summer** (`seasonPhase = 1.6`): the first
  harvest lands at ~2 min and the first winter at ~7 min. One constant;
  opening build orders stay as they are.
- **Scale the AI grace period with seats and era.** On Normal, no wave
  before the first autumn, and no all-in on a seat still in the Hamlet era
  before ~8 min (raids are still allowed). The early attack threshold
  (9 idle soldiers) could rise in FFAs, where several AIs can pile onto
  one neighbour.

*Target:* duel median 12–18 min, under 10% of eliminations in the Hamlet
era, and most matches see at least one winter. Measure with the sweep
command above.

**P2. Give wood a job in the army.** Cost bows and shafts in wood, e.g.
archer 50g + 25w, spearman 30g + 15w, crossbow 50g + 40w. Add one
gold-heavy sink late (research or a mercenary hire at the Market). Firewood
(new this session) is a first winter wood sink. *Target:* survivor hoards
within about 3:1 wood:gold instead of 18:1.

**P3. Retune the counter triangle.**
- Spearman: add a food cost (10–15) or raise gold to 50–55, so it stays
  the cavalry answer without being the best generalist. The flat +8 vs
  cavalry already carries the counter.
- Crossbowman: cut the cooldown from 12 to 9, or add a flat +4 vs
  ARM_ARMORED in the spirit of the spear bonus.

*Target:* off-counter matchups between 0.7 and 1.4 in the model, and
2–3× for intended counters. The model fits in 30 lines; keep it in
`docs/` and re-run it after every stat change.

**P4. Make the AI weather-aware.** The new systems are only half-used
until the AI plays them:
- Don't launch a wave into a blizzard or sandstorm (or hold one already
  marching).
- Raiders prefer fog and night.
- Read the forecast: delay a siege if rain is coming, push siege in a
  drought (fire spreads).
- Send idle peasants to burning buildings.

All of it is cheap to add in `aiCommandArmy` / `aiProduceAndTrain`.

**P5. Teach the player the weather.**
- A one-line forecast tooltip on the top bar ("Church: Storm in ~40s").
- Fire on the minimap.
- A "fight fire" right-click: peasants on a burning building douse
  instead of repairing.
- A help-sheet page covering wet bowstrings, fords in drought, wells
  watering fields, and firewood.

**P6. Asymmetry pass after P1–P3.** Re-measure civs and personas once
pacing changes, because longer games shift value toward Builders and
Hillfolk walls. If Marchers still trail, give hussars a bonus vs peasants
and wagons, so the raiding civ actually wins by raiding. If Builders still
dominate duels, start their first wave earlier.

### Implemented (16 Dec 2026)

Refactors: **S1** (`simstate.h`: one field list walked by save, load and
the hash), **S2** (`notify(owner, …)`; sim files no longer read
`g.localPlayer`), **S4** (`tickEntity`, `applyCommand`, `handleInput` split;
each split verified hash-identical). S3, S5, S6 and S7 are still open.

Dynamics: **P1** (campaign opens mid-summer; Normal grace 4 min; no wave
against a Hamlet-era seat before 8 min; +1 attack threshold per extra
rival in FFAs), **P2** (every soldier costs wood; the AI sells a runaway
woodpile), **P3** (spearman 35g 20w, crossbow cooldown 9 and +3 vs
armoured; the AI reads real costs and trains pikes in response to cavalry),
**P4** (no waves into or ahead of a blizzard/sandstorm, drought pushes and
rain delays attacks, raid clock runs faster in fog and at night, peasants
form a bucket line at a burning building — and so can the player, by
right-clicking it).

The sweep also found an AI bug that P1 alone couldn't fix: base defence
treated a neighbour's *buildings* inside its 22-tile alarm ring as
intruders and sent militia on attack-move into the next town, and idle
soldiers auto-attacked any building in reach. In 8-player games that razed
Hamlets inside the first minute. Defence now answers units only, with a
plain attack; idle aggro ignores unarmed buildings (attack-move and direct
orders still hit them).

| | before | after |
|---|---|---|
| duel median length | 6.9 min | 10.5 min |
| duels that reach the first winter | 4/24 | 22/24 |
| eliminations while still a Hamlet (2p / 4p / 8p) | 21% / 31% / 56% | 15% / 1% / 13% |
| first elimination, 8-player (median) | 2.3 min | 4.3 min |
| duel survivor hoard, wood : gold | 8.9k : 497 (18:1) | 2.8k : 1.2k (2.4:1) |
| duel wins Builder / Raider / Warlord | 13/19, 6/18, 5/11 | 9/19, 8/18, 5/11 |
| Marcher Lords duel wins | 4/13 | 7/13 |

Duels are still a little short of the 12–18 min target; the next knob is
the Normal grace period (`graceTicks` in `aiCommandArmy`). P5 (weather UX)
is partly done (fire right-click); P6 should be re-measured with humans.

### Round 2 (16 Dec 2026): accessibility, balance, fun

**Accessibility.** The in-game help was a key list; nothing explained how
the game is played. Added:
- a **rules page** (Tab in the `?` help): how to win, the economy, seasons
  and winter, weather, fire, eras, the counter triangle, terrain;
- an **advisor** on the bottom line when no message is showing: the one
  most useful next step (fire, a rival's site clock, winter stores,
  idle peasants, population cap, no barracks, too few soldiers, an
  affordable era). `V` toggles it; the choice is remembered.

**Civ balance** — new `tools/civ_matrix.sh`: every civ pair duels on 10
seeds with both seats swapped and the same AI temperament, so only the
civ differs (120 duels a run). Freeholders were 41% (no military edge);
now they gather +12%. Marcher Lords' cavalry training bonus 25% → 20%.
Once taxes and regrowth (below) made games longer, Hillfolk's +25% mining
put them at 58% over 240 duels; it's now +1 per swing (~12%). Final, over
240 duels: Freeholders 48%, Fenlanders 45%, Hillfolk 54%, Marchers 50%
(±4.7% at this sample size).

**Momentum.** `--verify` prints army sizes every 2 min. The side with the
bigger army at minute 4 or 8 wins only ~60% of duels: comebacks are common,
the game doesn't snowball.

**Fixes the sweeps turned up.**
- Sacred-site domination could finish at minute 6 in 8-player games,
  before anyone was allowed to march. The clock now runs from minute 8.
- Crowded maps stalled: survivors with no wood and no gold, armies of 3.
  Felled forest edges now **regrow** in spring/summer, each Town Hall or
  Castle collects a small **tax** (~22 gold a minute), and the AI trades
  surplus at the market sooner.
- Idle soldiers no longer start demolishing unarmed buildings on their
  own (they still fight units and towers; attack-move and orders hit
  anything) — a parked scout used to raze a neighbour's hall.

| | round 1 | round 2 |
|---|---|---|
| duel median length (target 12–18) | 10.5 min | 14.1 min |
| duels reaching the first winter | 22/24 | 24/24 |
| 4-player matches resolved in 48 min | 21/24 | 21/24 |
| 8-player matches resolved in 48 min | 2/8 | 9/16 |
| civ win-rate spread (civ matrix) | 41–57% (120 duels) | 45–54% (240 duels) |

**Switzerland map** (layout 9): see ARCHITECTURE.md "Regenerate the
Switzerland map". Real border, lakes, rivers and glaciers (Natural Earth)
and elevation (terrain tiles) at 2.12 km a tile; players start at real
cities; hospices, castles, mills, trading posts and historic mines are
where they really are. New terrain: **glacier** (walkable, slow, +3 sight,
1–2 HP lost per 4 s unless ale-warmed, unbuildable).

### How to re-run the numbers

```sh
tools/sweep.sh /tmp/sweep          # 24 duels + 24 four-player + 8 eight-player
WINTER_TICK=4500 python3 tools/sweep_analyze.py /tmp/sweep
```

(`WINTER_TICK` is when the first winter starts: 4500 since the campaign
opens in mid-summer; 9000 for the old spring start.) The analyzer prints median match length,
eliminations, era timings, wins by civ and persona, and hoards. It relies
on `--verify` printing a `match` line, the per-seat `eraT=` / `died=`
ticks and the `weather` probe line. `python3 tools/cost_model.py`
reprints the F3 matchup table.

