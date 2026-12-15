"""Estimate Masquerade's rating by playing parallel games against strength-limited Stockfish.

Usage: python tools/rating_match.py <stockfish.exe> [--games 80] [--levels 2500,2700,2850]
       [--tc 10+0.1] [--concurrency 7] [--mode max] [--threads 1] [--log rating_games.txt]
Standard library only. Masquerade itself is used as the referee for legal moves.
"""
import argparse
import math
import os
import subprocess
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ENGINE = os.path.join(ROOT, "masquerade.exe" if os.name == "nt" else "masquerade")

OPENINGS = """
e2e4 e7e5 g1f3 b8c6 f1b5 a7a6
e2e4 e7e5 g1f3 b8c6 f1c4 f8c5
e2e4 e7e5 g1f3 b8c6 d2d4 e5d4
e2e4 e7e5 f2f4 e5f4
e2e4 e7e5 g1f3 g8f6
e2e4 c7c5 g1f3 d7d6 d2d4 c5d4
e2e4 c7c5 g1f3 b8c6 f1b5
e2e4 c7c5 b1c3 b8c6 g2g3
e2e4 c7c5 c2c3 d7d5
e2e4 e7e6 d2d4 d7d5 b1c3 g8f6
e2e4 e7e6 d2d4 d7d5 e4e5 c7c5
e2e4 c7c6 d2d4 d7d5 b1c3 d5e4
e2e4 c7c6 d2d4 d7d5 e4e5 c8f5
e2e4 d7d5 e4d5 d8d5 b1c3 d5a5
e2e4 g7g6 d2d4 f8g7
e2e4 d7d6 d2d4 g8f6 b1c3 g7g6
e2e4 g8f6 e4e5 f6d5
d2d4 d7d5 c2c4 e7e6 b1c3 g8f6
d2d4 d7d5 c2c4 c7c6 g1f3 g8f6
d2d4 d7d5 c2c4 d5c4 g1f3 g8f6
d2d4 d7d5 c1f4 g8f6 e2e3 c7c5
d2d4 g8f6 c2c4 g7g6 b1c3 f8g7
d2d4 g8f6 c2c4 g7g6 b1c3 d7d5
d2d4 g8f6 c2c4 e7e6 b1c3 f8b4
d2d4 g8f6 c2c4 e7e6 g1f3 b7b6
d2d4 g8f6 c2c4 c7c5 d4d5 e7e6
d2d4 g8f6 c2c4 e7e5
d2d4 f7f5 g2g3 g8f6
d2d4 g8f6 g1f3 e7e6 c1g5
c2c4 e7e5 b1c3 g8f6
c2c4 c7c5 g1f3 g8f6
c2c4 g8f6 b1c3 e7e6
g1f3 d7d5 g2g3 g8f6
g1f3 g8f6 c2c4 g7g6
b2b3 e7e5 c1b2 b8c6
e2e4 e7e5 b1c3 g8f6 f2f4
e2e4 e7e5 d2d4 e5d4 d1d4 b8c6
d2d4 d7d5 g1f3 g8f6 c2c4 e7e6
e2e4 c7c5 g1f3 e7e6 d2d4 c5d4
e2e4 e7e5 g1f3 b8c6 b1c3 g8f6
""".strip().splitlines()


class Engine:
    def __init__(self, path, options):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        self.send("uci")
        self.until("uciok")
        for name, value in options.items():
            self.send(f"setoption name {name} value {value}")
        self.ready()

    def send(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def until(self, prefix):
        lines = []
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError(f"engine exited while waiting for '{prefix}'")
            lines.append(line.strip())
            if line.startswith(prefix):
                return lines

    def ready(self):
        self.send("isready")
        self.until("readyok")

    def quit(self):
        try:
            self.send("quit")
            self.p.wait(timeout=5)
        except Exception:
            self.p.kill()


def referee_state(ref, moves):
    ref.send("position startpos" + (" moves " + " ".join(moves) if moves else ""))
    ref.send("d")
    fen = next(l for l in ref.until("Checkers:") if l.startswith("Fen:"))[5:]
    ref.send("go perft 1")
    lines = ref.until("NPS:")
    legal = {l.split(":")[0] for l in lines if l.endswith(": 1")}
    return fen.split(), legal


def in_check_now(ref):
    ref.send("d")
    line = ref.until("Checkers:")[-1]
    return line != "Checkers:"


def insufficient(board):
    pieces = [c for c in board if c.isalpha() and c.lower() != "k"]
    return not pieces or (len(pieces) == 1 and pieces[0].lower() in "nb")


def play(args, game_no, level):
    opening = OPENINGS[(game_no // 2) % len(OPENINGS)].split()
    ours_white = game_no % 2 == 0
    base, inc = (float(x) for x in args.tc.split("+"))
    ours = theirs = ref = None
    try:
        ours = Engine(args.engine, {"Mode": args.mode, "Hash": args.hash, "Threads": args.threads})
        theirs = Engine(args.stockfish, {"Hash": args.hash, "UCI_LimitStrength": "true", "UCI_Elo": level})
        ref = Engine(args.engine, {"Hash": 1})
        players = (ours, theirs) if ours_white else (theirs, ours)
        clock = [base * 1000, base * 1000]
        moves, seen = list(opening), {}
        while True:
            fen, legal = referee_state(ref, moves)
            stm = 0 if fen[1] == "w" else 1
            key = " ".join(fen[:4])
            seen[key] = seen.get(key, 0) + 1
            if not legal:
                if in_check_now(ref):
                    return result(game_no, level, ours_white, moves, 1 - stm, "mate")
                return result(game_no, level, ours_white, moves, None, "stalemate")
            if int(fen[4]) >= 100 or seen[key] >= 3 or insufficient(fen[0]) or len(moves) >= 500:
                return result(game_no, level, ours_white, moves, None, "draw rule")
            engine = players[stm]
            engine.send("position startpos moves " + " ".join(moves))
            engine.send(f"go wtime {int(clock[0])} btime {int(clock[1])} "
                        f"winc {int(inc * 1000)} binc {int(inc * 1000)}")
            start = time.perf_counter()
            best = engine.until("bestmove")[-1].split()[1]
            clock[stm] -= (time.perf_counter() - start) * 1000
            if clock[stm] < -50:
                return result(game_no, level, ours_white, moves, 1 - stm, "time")
            clock[stm] = max(clock[stm], 1) + inc * 1000
            if best not in legal:
                return result(game_no, level, ours_white, moves, 1 - stm, "illegal move " + best)
            moves.append(best)
    finally:
        for e in (ours, theirs, ref):
            if e:
                e.quit()


def result(game_no, level, ours_white, moves, winner, reason):
    """winner: 0 white, 1 black, None draw."""
    score = 0.5 if winner is None else float((winner == 0) == ours_white)
    return {"game": game_no, "level": level, "white": ours_white, "moves": moves,
            "score": score, "winner": winner, "reason": reason}


def expected(rating, level):
    return 1.0 / (1.0 + 10 ** ((level - rating) / 400.0))


def estimate(games):
    """Maximum-likelihood rating against the nominal levels, with a 95% interval."""
    total = sum(g["score"] for g in games)
    if total <= 0 or total >= len(games):
        return None
    lo, hi = 0.0, 5000.0
    for _ in range(60):
        mid = (lo + hi) / 2
        if sum(expected(mid, g["level"]) for g in games) < total:
            lo = mid
        else:
            hi = mid
    slope = sum(expected(lo, g["level"]) * (1 - expected(lo, g["level"])) for g in games) * math.log(10) / 400
    spread = math.sqrt(sum((g["score"] - expected(lo, g["level"])) ** 2 for g in games))
    return lo, 1.96 * spread / slope


def record(g):
    """One game as headers plus UCI moves."""
    res = {0: "1-0", 1: "0-1", None: "1/2-1/2"}[g["winner"]]
    sf = f"Stockfish UCI_Elo {g['level']}"
    white, black = ("Masquerade", sf) if g["white"] else (sf, "Masquerade")
    return (f'[White "{white}"]\n[Black "{black}"]\n[Result "{res}"]\n[Termination "{g["reason"]}"]\n'
            f'[Variant "Standard"]\n\n{" ".join(g["moves"])} {res}\n\n')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stockfish")
    ap.add_argument("--engine", default=DEFAULT_ENGINE)
    ap.add_argument("--games", type=int, default=80, help="games per level")
    ap.add_argument("--levels", default="2500,2700,2850")
    ap.add_argument("--tc", default="10+0.1")
    ap.add_argument("--concurrency", type=int, help="games at once (default: what fits on the cores)")
    ap.add_argument("--threads", type=int, default=1, help="search threads for Masquerade (Stockfish keeps 1)")
    ap.add_argument("--mode", default="max")
    ap.add_argument("--hash", type=int, default=64)
    ap.add_argument("--log", default="rating_games.txt")
    args = ap.parse_args()
    cores = max(1, (os.cpu_count() or 4) // 2)  # physical cores on an SMT machine
    if args.concurrency is None:
        args.concurrency = max(1, cores // args.threads if args.threads > 1 else cores - 1)
    levels = [int(x) for x in args.levels.split(",")]
    jobs = [(n, level) for level in levels for n in range(args.games)]
    done, errors, lock, start = [], 0, threading.Lock(), time.time()
    with ThreadPoolExecutor(args.concurrency) as pool, open(args.log, "w") as out:
        futures = [pool.submit(play, args, n, level) for n, level in jobs]
        for f in as_completed(futures):
            try:
                g = f.result()
            except Exception as ex:
                errors += 1
                print("game failed:", ex, flush=True)
                continue
            with lock:
                done.append(g)
                out.write(record(g))
                out.flush()
            if len(done) % 20 == 0:
                print(f"{len(done)}/{len(jobs)} games, {time.time() - start:.0f}s", flush=True)
    print()
    for level in levels:
        games = [g for g in done if g["level"] == level]
        w = sum(g["score"] == 1 for g in games)
        d = sum(g["score"] == 0.5 for g in games)
        print(f"vs {level}: +{w} ={d} -{len(games) - w - d}")
    reasons = {}
    for g in done:
        reasons[g["reason"]] = reasons.get(g["reason"], 0) + 1
    print("endings:", reasons, "failed games:", errors)
    est = estimate(done)
    if est:
        print(f"estimated rating: {est[0]:.0f} +/- {est[1]:.0f} (Stockfish UCI_Elo scale, tc {args.tc}, {args.threads} thread(s))")
    else:
        print("all games won or all lost: choose different levels")


if __name__ == "__main__":
    main()
