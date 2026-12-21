# Masquerade: a UCI chess engine with personalities

Masquerade is a chess engine written from scratch in C++20. It uses no chess libraries and no
dependencies beyond the standard library. It speaks UCI, so it works in any chess GUI, in a Python
script or as a Lichess bot. It has six playing styles you can switch between: `max`, `aggressive`,
`human` (set to any Elo from 400 to 2500), `solid`, `chaos` and `grinder`. An optional
`DynamicMood` setting changes how much risk it takes depending on the score.

---

## Progress from v1.0 to v2.1

| Version | Date (2026) | What changed | Gain over the previous version | Rating, 1 thread | Rating, 4 threads | Speed (nodes/s) |
|---|---|---|---:|---:|---:|---:|
| **v1.0** | 14 Dec | First baseline | – | about 2870 | – | 1.75 M |
| **v1.1** | 14 Dec | Multi-core search (Lazy SMP) | +209 ± 55 (4 threads against 1) | not measured | not measured | 1.70 M |
| **v1.2** | 14 Dec | Better search | +61 ± 34 | 2930 ± 72 | 3014 ± 63 | 1.55 M |
| **v1.3** | 15 Dec | Evaluation weights fitted from game results | +134 ± 57 | 2952 ± 48 | 3014 ± 64 | 1.50 M |
| **v2.0** (first tagged v1.4) | 16 Dec | Neural network (NNUE) evaluation for `max` | +106 ± 49 | not measured | 3205 ± 67 | 1.11 M |
| **v2.1** | 16 Dec | AVX2 code for the neural network | +116 ± 45 | not measured | not measured | 1.81 M |

* **Gain** is in Elo, from self-play at 5 s + 0.05 s (106 to 191 games each), on one thread except
  where noted. Self-play usually shows larger gains than play against other engines, and a test that
  stops as soon as it passes tends to overstate them, so do not add the numbers up.
* **Ratings** are on Stockfish 19's `UCI_Elo` scale at 10 s + 0.1 s. They are not FIDE, chess.com or
  engine-list ratings, and the scale stops at 3190.
* **Speed** is one thread in `bench`, the median of 5 runs. Versions that evaluate or search
  differently do different work per node, so a lower number does not mean weaker play.

---

## Build (one command)

| Platform | Command | Result |
|---|---|---|
| **Windows** | `build.bat` | `masquerade.exe` |
| **Linux / macOS** | `sh build.sh` | `./masquerade` |
| Any (manual) | `g++ -std=c++20 -O3 -march=native -flto -DNDEBUG -pthread src/*.cpp -o masquerade` | |
| Any (CMake) | `cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release` | |

* `build.bat` uses `g++` or `clang++` if one is on your PATH. Otherwise it finds Visual Studio
  through `vswhere` and builds with MSVC (`/O2 /GL /LTCG`, which is MSVC's top optimisation level).
* You need GCC 10+, Clang 12+ or Visual Studio 2022 (2019 16.11+ also works).
* `-march=native` tunes the binary for your CPU. Drop it if you want a binary that runs on other
  machines.
* The MSVC build uses `/arch:AVX2`, so its binary needs a CPU with AVX2 (most from about 2014 on).
  For an older CPU, remove that flag from `build.bat` (with CMake: `-DMASQUERADE_NATIVE=OFF`). The
  network then runs on plain scalar code: same moves, lower speed.

## Quick start

```sh
masquerade perft          # move-generator verification suite (21 positions, < 1 s)
masquerade perft full     # deeper version (~0.8 billion nodes)
masquerade bench          # 18-position benchmark: node count (build signature), nodes/second
masquerade match aggressive solid games 2 movetime 500      # watch two personalities play
masquerade                # no arguments = UCI mode (this is what GUIs launch)
```

### Using it in a GUI
Add `masquerade.exe` (or `masquerade`) as a UCI engine in Arena, Cute Chess, BanksiaGUI, En
Croissant, ChessBase or Scid. Then pick a style with the **Mode** option.

### Python (python-chess)
```python
import chess, chess.engine
engine = chess.engine.SimpleEngine.popen_uci("./masquerade")
engine.configure({"Mode": "human", "TargetElo": 1200})
board = chess.Board()
result = engine.play(board, chess.engine.Limit(time=1.0))
print(result.move)
engine.quit()
```

### Lichess bot (lichess-bot)
In `config.yml`, set `engine.dir`/`engine.name` to point at the binary and add, for example:
```yaml
  uci_options:
    Mode: aggressive        # or human, with TargetElo
    TargetElo: 1600
    DynamicMood: true
    Hash: 128
```

---

## Cheat sheet: which mode to use

| You want to… | Mode | Also set |
|---|---|---|
| Analyse a game or find the best move | `max` | `Threads` to your core count, `MultiPV` 3 to compare lines |
| Get the strongest opponent or run a bot at full strength | `max` | `Threads` to your core count |
| Play an opponent you can beat | `human` | `TargetElo`: start low and raise it as you win |
| Practise defending against attacks | `aggressive` | |
| Practise against a patient, positional player | `solid` | |
| Get wild, unbalanced games full of tactics | `chaos` | |
| Practise endgames and long, grinding games | `grinder` | |

### Switching modes during a game

You can change `Mode` between moves. **To play the strongest moves, stay on `max` the whole game.**
The other choices below are for style. They follow from what each mode is designed to do, and
switching mid-game has not been tested.

| Stage or situation | Strongest | For style |
|---|---|---|
| Opening | `max` | `chaos` for gambits, `solid` for a quiet start |
| Middlegame | `max` | `aggressive` to attack the king, `solid` to keep control |
| Endgame | `max` | `grinder` to press a small edge |
| You are ahead | `max` | `solid` or `grinder` to simplify and hold on |
| You are behind | `max` | `chaos` to muddy the position |

To have this adjust on its own, turn on `DynamicMood` instead: it reacts to the score, not to the
stage of the game.

### Tips

* **Not sure?** Use `max`.
* **For analysis, stick to `max`.** The other styles value positions differently and may play a move
  that is not the one they score highest.
* **The styles are still strong.** `aggressive`, `solid`, `chaos` and `grinder` change how the engine
  plays, not how hard it tries. For an easier game, use `human`.
* **`TargetElo` is not a real-world rating.** A higher number beats a lower one, but 1200 here may not
  feel like a 1200 player online.
* **`DynamicMood`** adds more risk when the engine is behind and more caution when it is ahead. Turn
  it on for livelier games and leave it off for analysis.

---

## Personalities

Each style changes two things:

1. **Evaluation weights**: how much each part of the evaluation counts. Some of these apply only
   to the engine's own side. For example, `aggressive` values its own attack on the enemy king at
   210% but its own king's safety at only 85%.
2. **Choosing the move**: the engine searches several candidate moves at once (MultiPV). It then
   picks, among the moves that score within a set margin of the best one, the move that best fits
   its style (checks, pressure on the king, sacrifices, trades, how complex the position becomes,
   retreats, pawn breaks, passed-pawn pushes and so on). When a mate is on the board, every style
   plays the objectively best move.

| Mode | What it plays like |
|---|---|
| `max` | Full strength, objective play. Scores positions with a neural network (NNUE); no handicap, no style margin. |
| `aggressive` | Relentless attacker. King-attack weight ×2.1, forward piece activity ×2.2, mobility and threats raised. Sacrificed pawns and minor pieces count less while its king attack is strong. It gives itself more credit for compensation after a sacrifice, prefers to keep pieces on the board and likes opposite-side castling. Contempt +45. From moves within 30 cp of the best it favours checks, pressure on the king and sacrifices, and avoids retreats and trades. |
| `human` | Simulates a player of rating `TargetElo` (400–2500). Search depth (1–10 ply), how many follow-up captures it calculates, quiet checks (only from 1800), number of candidate moves (10 at 400, 4 at 2500), evaluation noise and the "temperature" of its move choice all scale smoothly with rating. It picks among the candidates by softmax sampling with human biases: it likes captures, recaptures, checks, obvious threats, developing moves, castling and central pawn pushes, and it tends to miss quiet retreats. On most turns it also does a quick check for hanging pieces, missed free material and mate in one, and rejects moves that lose two pawns or more. Stronger settings remember to do this more often (45% of turns at 400, 80% at 1100, 93% at 1600), so weak settings still make real blunders. |
| `solid` | Positional squeezer. King safety ×1.5, pawn structure ×1.5, bishop pair and outposts ×1.25, more weight on space. It gives itself only 55% credit for compensation after a sacrifice and slightly prefers low tension. From moves within 15 cp of the best it picks the least complex, castles early and avoids speculative moves. |
| `chaos` | Gambits and complications. Rewards tension (pieces under attack), unbalanced material and pawn structures, opposite-side castling, a little evaluation noise, 150% credit for sacrifice compensation, and avoids trades. Contempt +60. From moves within 45 cp of the best it picks the most complex and double-edged. |
| `grinder` | Endgame technician. Passed pawns ×1.75, endgame king activity ×2.2, pawn weaknesses ×1.4. A strong trade bonus when ahead (it keeps pieces on when behind). Prefers trades and passed-pawn pushes, and patiently presses small edges. Contempt +25. |
| `DynamicMood` | Works with any mode. When behind, it plays sharper: more weight on attack and sacrifice compensation, more tension, avoids trades, higher contempt and a wider style margin. When ahead, it tightens up: more weight on king safety, seeks trades, avoids complications. It explains each change in an `info string`. |

## UCI options

| Option | Type | Default | Meaning |
|---|---|---|---|
| `Mode` | combo | `max` | `max`, `aggressive`, `human`, `solid`, `chaos`, `grinder` |
| `TargetElo` | spin 400–2500 | 1500 | Strength used by `human` mode |
| `DynamicMood` | check | false | Changes risk appetite based on the score |
| `NNUE` | check | true | `max` scores positions with the neural network. Off: the handcrafted evaluation. The styles, `human` and `DynamicMood` always use the handcrafted one |
| `MultiPV` | spin 1–10 | 1 | Number of lines reported (styles may search more internally) |
| `Hash` | spin 1–4096 | 64 | Transposition table size in MB |
| `Contempt` | spin −200–200 | 10 | Draw-avoidance bias in cp (each style adds its own bonus on top) |
| `Move Overhead` | spin 0–5000 | 30 | ms held back per move for GUI and network lag |
| `Seed` | spin | 0 | 0 = random each time; anything else makes `human`/`chaos` repeatable |
| `UCI_LimitStrength` / `UCI_Elo` | check / spin | false / 1500 | Standard strength-limit options; turning them on switches to `human` mode at `UCI_Elo` |
| `Threads` | spin 1–64 | 1 | Search threads (Lazy SMP: all threads search the same position and share the hash table). `human` mode always uses one |
| `Clear Hash`, `Ponder` | | | Supported for GUI compatibility |

Supported commands: `uci`, `isready`, `ucinewgame`, `position startpos|fen … moves …`,
`go [wtime btime winc binc movestogo depth nodes movetime infinite ponder searchmoves]`, `stop`,
`ponderhit`, `setoption`, `quit`. Extra commands: `d` (show the board), `eval` (evaluation
breakdown for the current Mode), `bench [depth]`, `perft <depth>` / `go perft <depth>`.

Example session (real output, abridged):
```
setoption name MultiPV value 3
position startpos moves e2e4 e7e5 g1f3
go depth 8
info depth 8 seldepth 14 multipv 1 score cp -34 nodes 16341 nps 1634100 hashfull 5 time 10 pv g8f6 b1c3 f8d6 d2d4 e5d4 f3d4 e8g8 d4f5
info depth 8 seldepth 13 multipv 2 score cp -42 nodes 16341 nps 1634100 hashfull 5 time 10 pv b8c6 f1c4 g8f6 b1c3 f8d6 d2d3 h8f8 c1e3
info depth 8 seldepth 17 multipv 3 score cp -60 nodes 16341 nps 1634100 hashfull 5 time 10 pv d7d6 f1c4 b8c6 d2d4 e5d4 f3d4 g8f6 b1c3
bestmove g8f6 ponder b1c3
```

---

## Self-play arena

```
masquerade match <A> [vs] <B> [options]
   players : max | aggressive | solid | chaos | grinder | human <elo> | human:<elo>
   options : games N | movetime MS | depth D | nodes N | tc SEC+INC | hash MB
             mood | moodA | moodB | fen "<FEN>" | book | nobook | maxmoves N
             seed N | pgn FILE | explain | quiet
```

Examples:
```sh
masquerade match aggressive vs solid games 2 movetime 500 explain
masquerade match human 1200 chaos tc 60+1
masquerade match grinder max games 4 depth 8 pgn games.pgn
masquerade match human:800 human:1600 games 6 movetime 100 quiet
masquerade match solid chaos fen "r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP1BBPPP/R2QK2R w KQ - 4 9"
```
Colours alternate between games. When more than one game is played, each pair of games starts from
the next line in a built-in set of 12 openings (Ruy Lopez, Sicilian, King's Gambit, and so on). As
the game runs, each move is printed with its evaluation, depth and time; `explain` also prints why
the style chose that move. A full PGN is printed at the end (and appended to `pgn FILE`), with
results decided by mate, stalemate, threefold repetition, the 50-move rule, insufficient material,
flag fall, or a move-limit draw.

Example output (`explain`):
```
  3.  e4       {+0.07/13, 150ms}   [aggressive]
        -> aggressive style: plays e2e4 (7cp, style +11) over c1f4 (9cp)
  3... Nxe4     {-0.40/13, 122ms}   [solid]
  ...
 12.  Bxg6     {+0.25/15, 150ms}   [aggressive]
```

---

## How it works

| File | Contents |
|---|---|
| `src/types.h` | Types, 16-bit move encoding (all four promotion pieces, en passant, castling flags) |
| `src/bitboard.*` | Magic bitboards (magics found at startup with a fixed seed), attack tables, line/between masks |
| `src/position.*` | Board state, Zobrist hashing (including a separate pawn key), make/unmake, FEN, castling rights, en passant, legality via pins/checkers, SEE, SAN, threefold/50-move/insufficient-material rules |
| `src/movegen.*` | Bitboard pseudo-legal generation (all, captures, quiets) plus a legality filter |
| `src/perft.cpp` | `perft`, divide, and the 21-position verification suite (start position, Kiwipete, positions 3–6, illegal en passant, castling through check, underpromotions, stalemate traps…) |
| `src/nnue.*`, `src/nnue_net.cpp`, `nnue/` | The neural network used by `max`: (768 → 256) × 2 → 1 with incremental updates. `src/nnue_net.cpp` holds its weights; `nnue/` converts data, trains it in PyTorch and exports it. Trained on 29 million quiet positions scored by Stockfish, from the [Lichess evaluation database](https://database.lichess.org/#evals) (CC0) |
| `src/eval_weights.h`, `tuner/` | The evaluation's weights, and the separate Texel tuner that fits them from game results (see `tuner/README.md`). The tuner is not part of the engine |
| `src/eval.*` | Tapered evaluation (middlegame/endgame by game phase): material + piece-square tables; cached pawn structure (passed, isolated, doubled, backward, connected/phalanx chains); king safety (attack units on the king zone, safe checks, weak squares, shelter, pawn storms, open files); mobility; outposts; bishop pair; bad bishop; rooks on open/semi-open files and the 7th; space and centre control; threats; endgame king activity; mop-up; drawish-endgame scaling; personality style terms |
| `src/tt.h` | Transposition table: 2-entry buckets, replacement by depth and age, mate scores adjusted by distance from the root. Shared by all threads without locks (each entry is stored XOR-checked against its key, so a half-written entry reads as a miss) |
| `src/search.*` | Iterative deepening, aspiration windows, PVS, quiescence (captures, queen promotions, check evasions, quiet checks at the first ply). Pruning: null move, ProbCut, reverse futility, razoring, futility, late-move, history and SEE pruning, mate distance. Depth: late-move reductions with a deeper or shallower re-search, singular and check extensions, internal iterative reduction. Move ordering: hash move, captures by MVV-LVA, SEE and capture history, killers, countermoves, history and continuation history. Also contempt, MultiPV, time management, the style/human move pickers, and Lazy SMP helper threads (the main thread picks the move; helpers only feed the shared hash table) |
| `src/history.h` | The history tables behind move ordering, and correction history, which adjusts the static evaluation by how far past searches disagreed with it |
| `src/uci.*` | UCI loop. The search runs on its own thread so `stop`/`ponderhit` take effect immediately |
| `src/tools.cpp` | `bench` and the self-play arena |

**Time management.** The engine budgets about remaining time ÷ moves to go plus ¾ of the
increment, with a hard limit of 5× the budget (and never more than 40% of the clock). It thinks
longer in sharp positions (many captures available, or in check), less when there are only a few
legal moves, and longer still while its best move keeps changing or its score is dropping.
`movetime`, `depth`, `nodes` and `infinite` are honoured exactly (with several threads, `nodes`
counts the main thread's nodes only).

## Measured results (from my own test runs)

Measured on a Ryzen 7 5700X, MSVC build. Each line says which version it was measured with.

* **Rating of v2.0 with 4 threads:** about **3205 ± 67** on Stockfish 19's `UCI_Elo` scale, 10 s + 0.1 s
  per game (80 games: 23 wins, 9 draws, 8 losses against the 3000 setting and 20, 18, 2 against 3100).
  `UCI_Elo` stops at 3190, so read this as "about the top of that scale". v2.0 has not been measured
  on one thread.
* **Rating of v1.3:** about **2952 ± 48** on Stockfish 19's `UCI_Elo` scale, one thread, 10 s + 0.1 s per
  game (160 games: 41 wins, 18 draws, 21 losses against the 2850 setting and 25, 22, 33 against
  3000). This is not a chess.com, FIDE or engine-list rating. Measure it yourself with
  `python tools/rating_match.py <stockfish>`. v1.2 measured 2930 ± 72, so the large self-play gain
  of v1.3 is much smaller on this scale.
* **Rating of v1.3 with 4 threads:** about **3014 ± 64** on the same scale and time control (80 games, 40
  each against 3000 and 3100: 23 wins, 26 draws, 31 losses; add `--threads 4` to the script). v1.2
  measured the same, 3014 ± 63.
* **Gains between versions:** see [the progress table](#progress-from-v10-to-v21).
* **Perft:** all 21 suite positions match the published counts. Raw move generation runs at about
  140 M nodes/s.
* **Search speed** (v2.1, one thread): about 1.8 M nodes/s in `bench`. v2.0 did about 1.1 M with the
  same moves and node counts.
* **Tactics** (measured with v1.0): 18 of 19 positions taken from the first 20 "Win At Chess" tests,
  at 1 s per move.
* **Human ratings rank in the right order** (v2.1.1): over 24 games each, `human 600` scored 15/24
  against `human 400`, `human 1100` scored 24/24 against `human 600` and `human 1600` scored 24/24
  against `human 1100`.
* **Human ratings against Stockfish** (v2.1.1, 40 games each, 10 s + 0.1 s, accurate to about ± 100 to
  120): `human 1133` plays like Stockfish's `UCI_Elo` 1141, `1450` like 1467, `1600` like 1547 and
  `2000` like 1991. Stockfish cannot be set below 1320, so settings under that are estimates. This is
  Stockfish's scale, not a chess.com or FIDE rating, and human players may find the settings stronger
  or weaker. Before v2.1.1 the low settings played stronger than their number (1133 scored about 1253)
  and 1600 weaker (about 1431).
* **The styles and `human` did not change in v2.0:** with the same seed, they chose the same move as
  v1.3 in 200 of 200 positions for each of the four styles and four `human` ratings. Only `max` uses
  the network, so the gap between `max` and the styles is now wider.
* **Styles cost some strength** (measured with v1.0, too few games to rank them): in 4-game matches
  at 8 s + 0.08 s, `max` beat `aggressive` and `chaos` 4–0 and `solid` 3–1, while `grinder` scored
  2.5–1.5 against `max`.
* **The styles really differ** (v2.0): over 200 opening positions at depth 10, the chosen move
  differed from `max`'s in 66% (`aggressive`), 65% (`solid`), 69% (`chaos`), 66% (`grinder`) and 84%
  (`human 1600`) of them.
