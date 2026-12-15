# Development and testing workflow

No strength change goes into `main` unless it has beaten the current baseline in an SPRT test.

## The command

On a feature branch, with the change committed:

```
python tools/sprt.py
```

For a multi-core branch (the candidate gets the threads, the old baseline stays on one):

```
python tools/sprt.py --threads 4
```

For a faster verdict on a change expected to gain a lot (20 Elo or more):

```
python tools/sprt.py --quick
```

It plays at 5+0.05, 7 games at once, with elo1=20. Any option given explicitly overrides the preset.
It is less sensitive: a small real gain will usually FAIL, and a change that only helps at longer
time controls may not show.

For a first screen in a few minutes, give each move a fixed number of nodes instead of a clock:

```
python tools/sprt.py --nodes 30000
```

It plays one game per logical core but one, about 200 games a minute on an 8-core PC. A busy PC cannot cause time losses or change the moves.
It searches much less deeply than a real game and ignores speed, so it only says whether a change is
worth testing properly: a fixed-node PASS cannot be promoted. Use it for evaluation and search ideas,
not for anything that changes speed or time management.

## Steps for every upgrade

1. `git switch main` then `git switch -c feat/<one-thing>`. **One change per branch.**
2. Make the change. Build (`build.bat`) and run `masquerade bench`.
   * A pure refactor must give **exactly** the same node count as before.
   * A search or evaluation change will give a different count. It must end with `Bench result : OK`.
3. Commit, then run `python tools/sprt.py`.
4. **PASS:** `git switch main`, `git merge --no-ff feat/<one-thing>`, then
   `python tools/sprt.py promote v1.1` (next number). This builds `main`, stores it read-only in
   `baselines/`, records its hash, commits and tags.
5. **FAIL, INVALID or INCONCLUSIVE:** do not merge.

Other branches still open must then merge `main` and be tested again against the new baseline.

## What the runner does

1. Refuses to start if engine sources are uncommitted, you are on `main`, the branch is behind
   `main`, `main` has engine changes the baseline lacks, or the baseline file's hash has changed.
2. Builds the candidate from the committed `HEAD` in a separate checkout.
3. Runs `perft`, `bench` (every returned move is checked for legality) and fastchess's UCI
   compliance check.
4. Plays the SPRT match and writes everything to `test-runs/<time>_<branch>/`.

| Setting | Default |
|---|---|
| Time control | 10+0.1 |
| Concurrency | 4 games (lowered automatically if threads × games would exceed 8 cores) |
| Openings | `tools/openings/noob_4moves_12k.epd`, random order with seed 1, each played with both colours |
| SPRT | elo0=0, elo1=10, alpha=0.05, beta=0.05, plain (logistic) Elo |
| Adjudication | draw: from move 40, 8 moves within 0.10; win: 3 moves beyond 6.00, both engines agreeing; 200-move limit |
| Hash | 64 MB each |

The openings and their order are the same on every run. The games themselves are not, because a
timed search depends on the clock. `bench` is the part that is exactly reproducible.

## Verdicts

| Verdict | Meaning | Exit code |
|---|---|---|
| PASS | Evidence that the candidate is stronger (LLR reached +2.94) | 0 |
| FAIL | Evidence that it is not a 10 Elo gain (LLR reached −2.94) | 1 |
| INVALID | A time loss, crash or illegal move, or fastchess stopped with an error. Fix it and rerun | 1 |
| INCONCLUSIVE | Interrupted, or `--max-games` reached | 1 |
| ABORTED | A precondition failed and no games were played | 2 |

With alpha and beta at 0.05 there is about a 5% chance of passing a change that is worth nothing.
A PASS does not measure the size of the gain precisely: the Elo figure from a run that stopped early
tends to overstate it.

## How long it takes

It depends on how big the real gain is. Big gains stop quickly; tiny or zero gains take thousands of
games. Keep the PC otherwise idle and stop it from sleeping, or the run may lose games on time.

## Other cases

* **Small patches** (expected under 10 Elo): `--elo1 5`, which needs about four times as many games.
* **Simplifications** that should only not lose strength: `--elo0 -5 --elo1 0`.
* **Test against an older baseline:** `--base v1.0`.

## Setup on a new machine

* **fastchess** (not in Git): download `fastchess-windows-x86-64.zip` from
  <https://github.com/Disservin/fastchess/releases/tag/v1.8.3-alpha> and put `fastchess.exe` in
  `tools/bin/`. SHA-256 of the zip:
  `e4c66cceec4122d0638022da55e6841487a1dd9a4819685893749dbd7c645033`.
* **Openings:** a fixed sample of 12,000 positions from `noob_4moves.epd` in
  [official-stockfish/books](https://github.com/official-stockfish/books) (CC0).
* **Baselines** live only on this PC (`baselines/` is not in Git). If one is lost, check out its tag,
  build it, copy the binary back and update its `sha256` in `tools/baselines.json`.

## Baselines

| Name | Bench | Notes |
|---|---|---|
| v1.0 | 1234982 | About 2870 on Stockfish 19's `UCI_Elo` at 10+0.1 (`tools/rating_match.py`) |

Later baselines are listed in `tools/baselines.json`.
