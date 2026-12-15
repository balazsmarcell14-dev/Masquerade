# Texel tuner

Fits the weights of the base (`max`) evaluation to game results and writes `src/eval_weights.h`.
It is a separate program: `masquerade.exe` contains none of this code, and the engine's evaluation
records nothing unless it is compiled with `MASQ_TRACE` (only `tuner/build.bat` does that).

## Run it

```
tuner\build.bat
tuner\texel.exe tuner\data\quiet-labeled.v7.epd --check                       report only
tuner\texel.exe tuner\data\quiet-labeled.v7.epd --lambda 1e-8 --out src\eval_weights.h
build.bat
masquerade bench
```

Then test the result with `python tools/sprt.py` like any other change (see `TESTING.md`).

## Data

`quiet-labeled.v7.epd` from the Zurichess tuner (1,428,000 positions labelled with the game result):
<https://bitbucket.org/zurichess/tuner/downloads/quiet-labeled.v7.epd.gz>. Put it in `tuner/data/`
(not in Git). Any EPD with lines like `<fen> c9 "1-0";` works.

The tuner drops positions that are in check, have no legal move, are not quiet (a capture
sequence found by a small quiescence search changes the score) or are already decided
(|eval| > 2000). With v7 that leaves 1,230,767; 10% of them, chosen with a fixed seed, are held
out for validation.

## How it works

1. Every position is evaluated once with a trace: for each weight, White's count minus Black's
   (`src/eval_trace.h`). The linear part of the score is then a dot product, so one pass over
   1.1 million positions takes about 25 ms on 16 threads. King danger (`units^2 / 96`) is not
   linear; its inputs are stored and it is computed exactly, with its gradient.
2. The tuner checks that this model reproduces `evaluate()` (mean difference under 1 cp).
3. It finds the sigmoid constant `K` for the current weights, `P = 1 / (1 + 10^(-K E / 400))`.
4. Adam, full batch, with a small L2 pull towards the starting weights (`--lambda`) and bounds:
   material within 30%, other terms within max(60, 50%). Single terms keep their sign, because the
   styles multiply them and a flipped sign would reverse a style's preference. Piece-square and
   mobility tables may cross zero. `Activity` and `KingCenterEg` are not tuned: they duplicate the
   piece-square tables and exist as levers for the aggressive and grinder styles.
5. A better fit tends to scale every weight up together (the same as a larger `K`), which would
   shift the search's pruning margins, which are in centipawns. The result is divided back so new
   scores regress on old ones with slope 1. `--free-scale` turns this off.
6. Weights are rounded and written in the same layout.

The styles are not tuned: they scale the tuned base terms by their own percentages (`EvalParams`).
