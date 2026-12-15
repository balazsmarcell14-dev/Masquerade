"""A/B + SPRT testing of the current branch against a frozen baseline, using fastchess.

  python tools/sprt.py                 test the committed HEAD of the current branch
  python tools/sprt.py --threads 4     same, giving only the candidate 4 search threads
  python tools/sprt.py --nodes 30000   fast screen with a fixed node count per move (cannot be promoted)
  python tools/sprt.py promote v1.1    after merging a PASSed branch: freeze main as the new baseline

Exit code 0 means PASS (or a successful promotion). See TESTING.md. Standard library only.
"""
import argparse
import datetime
import glob
import hashlib
import json
import math
import os
import re
import shutil
import stat
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = ".exe" if os.name == "nt" else ""
FASTCHESS = os.path.join(ROOT, "tools", "bin", "fastchess" + EXE)
BOOK = os.path.join(ROOT, "tools", "openings", "noob_4moves_12k.epd")  # 12,000 positions, each 8 plies deep
REGISTRY = os.path.join(ROOT, "tools", "baselines.json")
RUNS = os.path.join(ROOT, "test-runs")
SOURCES = ["src", "build.bat", "build.sh", "CMakeLists.txt"]  # what decides how the binary plays


class Abort(Exception):
    pass


def git(*args, check=True):
    r = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True)
    if check and r.returncode:
        raise Abort(f"git {' '.join(args)}: {r.stderr.strip()}")
    return r.stdout.strip() if check else r


def fingerprint(ref):
    """Identifies the engine sources of a commit, ignoring docs and test tooling."""
    ids = [git("rev-parse", f"{ref}:{p}") for p in SOURCES]
    return hashlib.sha256("".join(ids).encode()).hexdigest()[:16]


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def registry():
    with open(REGISTRY, encoding="utf-8") as f:
        return json.load(f)


def build(ref, run_dir, name):
    """Builds `ref` in a throwaway checkout, so uncommitted files and the working exe play no part."""
    checkout = os.path.join(run_dir, "checkout")
    git("worktree", "add", "--quiet", "--detach", checkout, ref)
    try:
        cmd = ["cmd", "/c", os.path.join(checkout, "build.bat")] if os.name == "nt" else ["sh", "build.sh"]
        r = subprocess.run(cmd, cwd=checkout, capture_output=True, text=True, errors="replace")
        built = os.path.join(checkout, "masquerade" + EXE)
        if r.returncode or not os.path.exists(built):
            raise Abort("build failed:\n" + r.stdout[-3000:] + r.stderr[-2000:])
        out = os.path.join(run_dir, name + EXE)
        shutil.copy2(built, out)
        compiler = next((l for l in r.stdout.splitlines() if l.startswith("Building with")), "")
        return out, compiler.replace("Building with", "").strip(" .")
    finally:
        git("worktree", "remove", "--force", checkout, check=False)


def sanity(engine):
    """perft + bench. Returns the bench node count; raises on any failure or illegal move."""
    perft = subprocess.run([engine, "perft"], capture_output=True, text=True, timeout=600)
    if perft.returncode:
        raise Abort("perft FAILED:\n" + perft.stdout[-2000:])
    bench = subprocess.run([engine, "bench"], capture_output=True, text=True, timeout=1800)
    nodes = re.search(r"Total nodes\s*:\s*(\d+)", bench.stdout)
    if bench.returncode or not nodes:
        raise Abort(f"bench FAILED (exit code {bench.returncode}):\n" + bench.stdout[-2500:])
    return int(nodes[1])


def new_run_dir(label):
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    path = os.path.join(RUNS, f"{stamp}_{re.sub(r'[^A-Za-z0-9._-]+', '-', label)}")
    os.makedirs(path)
    return path


def check_branch(args, base):
    """Refuses to test anything that is not exactly one committed change on top of the baseline."""
    branch = git("rev-parse", "--abbrev-ref", "HEAD")
    if git("status", "--porcelain", "--", *SOURCES):
        raise Abort("engine sources have uncommitted changes: commit them first, so you test what you merge")
    if args.candidate:
        return branch
    if branch == "main":
        raise Abort("you are on main: create a feature branch first (git switch -c feat/<name>)")
    if git("merge-base", "--is-ancestor", "main", "HEAD", check=False).returncode:
        raise Abort("this branch is behind main: merge or rebase main first")
    if fingerprint("main") != fingerprint(base["commit"]) and args.base is None:
        raise Abort(f"main has engine changes that are not in baseline {base['name']}: promote main first")
    print(f"Branch {branch}, commits on top of main:")
    print(git("log", "--oneline", "main..HEAD") or "  (none)")
    return branch


def run_match(args, run_dir, cand, base_path):
    threads = max(args.threads, args.base_threads)
    logical = os.cpu_count() or 2
    # Games on a clock stay within the physical cores. With fixed nodes a busy CPU cannot change the
    # moves, so every logical core but one can play.
    cores = max(1, logical - 1 if args.nodes else logical // 2)
    concurrency = min(args.concurrency, max(1, cores // threads))
    if concurrency != args.concurrency:
        print(f"Concurrency lowered to {concurrency} so that {threads}-thread games fit on {cores} cores")

    def engine(path, name, tc, n):
        spec = ["-engine", f"cmd={path}", f"name={name}", f"nodes={args.nodes}" if args.nodes else f"tc={tc}"]
        return spec + ([f"option.Threads={n}"] if n > 1 else [])

    cmd = [FASTCHESS,
           *engine(cand, "candidate", args.tc, args.threads),
           *engine(base_path, "baseline", args.base_tc or args.tc, args.base_threads),
           "-each", f"option.Hash={args.hash}",
           "-openings", f"file={BOOK}", "format=epd", "order=random", "-srand", str(args.seed),
           "-rounds", str(args.max_games // 2), "-repeat",  # each opening twice, colours swapped
           "-concurrency", str(concurrency),
           "-sprt", f"elo0={args.elo0}", f"elo1={args.elo1}", f"alpha={args.alpha}", f"beta={args.beta}",
           "model=logistic",
           "-draw", "movenumber=40", "movecount=8", "score=10",
           "-resign", "movecount=3", "score=600", "twosided=true",
           "-maxmoves", "200",
           "-pgnout", "file=games.pgn",
           "-log", "file=fastchess.log", "level=warn",
           "-events", "file=events.ndjson",
           "-ratinginterval", "20"]
    output = []
    proc = subprocess.Popen(cmd, cwd=run_dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace")
    try:
        with open(os.path.join(run_dir, "output.txt"), "w", encoding="utf-8") as log:
            for line in proc.stdout:
                output.append(line)
                log.write(line)
                log.flush()
                routine = line.startswith(("Started game", "Finished game"))
                if not routine or re.search(r"on time|illegal|disconnect|stall", line, re.I):
                    print(line, end="", flush=True)
        proc.wait()
    except KeyboardInterrupt:
        proc.kill()
        print("\nInterrupted.")
    return "".join(output)


def judge(args, run_dir, output):
    games, anomalies, players, reason = 0, [], {}, "interrupted"
    events = os.path.join(run_dir, "events.ndjson")
    if os.path.exists(events):
        with open(events, encoding="utf-8", errors="replace") as f:
            for line in f:
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if e["event"] == "game_started":
                    players[e["game"]] = f"{e['white']} (White) vs {e['black']}"
                elif e["event"] == "game_finished":
                    games += 1
                    if e["termination"] not in ("normal", "adjudication"):
                        anomalies.append(f"game {e['game']} {players.get(e['game'], '')}: "
                                         f"{e['termination']}: {e.get('reason', '')}")
                elif e["event"] == "tournament_finished":
                    reason = e["reason"]
    text = output
    log = os.path.join(run_dir, "fastchess.log")
    if os.path.exists(log):
        with open(log, encoding="utf-8", errors="replace") as f:
            text += f.read()
    bad = r"^.*(?:illegal|disconnect|stall|loses on time|startup failure|Fatal).*$"
    for m in re.findall(bad, output, re.I | re.M) + re.findall(bad, text[len(output):], re.I | re.M):
        if not m.startswith("Finished game"):  # finished games are already counted above
            anomalies.append(m.strip())
    if reason == "error":
        anomalies.append("fastchess stopped with an error (see output.txt)")

    llr = re.findall(r"LLR:\s*(-?[\d.]+)", output)
    llr = float(llr[-1]) if llr else 0.0
    upper = round(math.log((1 - args.beta) / args.alpha), 2)
    lower = round(math.log(args.beta / (1 - args.alpha)), 2)
    if anomalies or games == 0:
        verdict = "INVALID"
    elif llr >= upper:
        verdict = "PASS"
    elif llr <= lower:
        verdict = "FAIL"
    else:
        verdict = "INCONCLUSIVE"
    elo = re.findall(r"^Elo:\s*([^,]+)", output, re.M)
    score = re.findall(r"^Games:.*$", output, re.M)
    return {"verdict": verdict, "games": games, "llr": llr, "elo": elo[-1].strip() if elo else "?",
            "score": score[-1] if score else "", "anomalies": anomalies}


def cmd_test(args):
    if not os.path.exists(FASTCHESS):
        raise Abort(f"fastchess not found at {FASTCHESS} (see TESTING.md)")
    if not os.path.exists(BOOK):
        raise Abort(f"opening book not found: {BOOK}")
    entries = registry()
    base = next((b for b in entries if b["name"] == args.base), None) if args.base else entries[-1]
    if base is None:
        raise Abort(f"no baseline called {args.base}")
    base_path = os.path.join(ROOT, base["file"])
    if not os.path.exists(base_path):
        raise Abort(f"baseline binary missing: {base_path} (see TESTING.md)")
    if sha256(base_path) != base["sha256"]:
        raise Abort(f"baseline {base['name']} has been modified: its hash no longer matches tools/baselines.json")

    branch = check_branch(args, base)
    head = git("rev-parse", "HEAD")  # pinned now: you may switch branches while the match runs
    run_dir = new_run_dir("harness-test" if args.candidate else branch)
    if args.candidate:
        cand = os.path.join(run_dir, "candidate" + EXE)
        shutil.copyfile(args.candidate, cand)
        os.chmod(cand, 0o755)
        compiler = ""
    else:
        print("\nBuilding candidate from HEAD ...")
        cand, compiler = build(head, run_dir, "candidate")
        if compiler != base["compiler"]:
            print(f"WARNING: compiler is '{compiler}', the baseline was built with '{base['compiler']}'")

    print("Running perft and bench ...")
    nodes = sanity(cand)
    same = " (identical to baseline: search and eval unchanged)" if nodes == base["bench"] else ""
    print(f"bench: {nodes} nodes, baseline {base['name']}: {base['bench']}{same}")
    comp = subprocess.run([FASTCHESS, "--compliance", cand], capture_output=True, text=True,
                          errors="replace", timeout=600)
    if "passed all compliance checks" not in comp.stdout:
        raise Abort("UCI compliance check FAILED:\n" + comp.stdout[-2000:])
    print("UCI compliance: passed")
    if args.threads > 1:
        uci = subprocess.run([cand], input="uci\nquit\n", capture_output=True, text=True).stdout
        m = re.search(r"option name Threads type spin .*max (\d+)", uci)
        if not m or int(m[1]) < args.threads:
            raise Abort(f"the candidate does not support Threads={args.threads}")

    limit = f"{args.nodes} nodes per move" if args.nodes else (
        f"tc {args.tc}" + (f" vs {args.base_tc}" if args.base_tc else ""))
    print(f"\nSPRT [{args.elo0}, {args.elo1}] alpha={args.alpha} beta={args.beta}, {limit}, "
          f"baseline {base['name']}\nLogs: {run_dir}\n")
    result = judge(args, run_dir, run_match(args, run_dir, cand, base_path))
    result.update({
        "branch": branch, "head": head, "fingerprint": fingerprint(head),
        "baseline": base["name"], "bench": nodes, "tc": args.tc, "base_tc": args.base_tc or args.tc,
        "threads": args.threads, "elo0": args.elo0, "elo1": args.elo1, "seed": args.seed,
        "harness_test": bool(args.candidate), "nodes": args.nodes,
    })
    with open(os.path.join(run_dir, "result.json"), "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2)

    print("\n" + "=" * 70)
    print(f"VERDICT: {result['verdict']}   ({result['games']} games, LLR {result['llr']:.2f}, Elo {result['elo']})")
    if result["score"]:
        print(result["score"])
    print(f"Time losses / crashes / illegal moves: {len(result['anomalies']) or 'none'}")
    for a in result["anomalies"][:15]:
        print("  " + a)
    if result["verdict"] == "PASS" and args.nodes:
        print("\nScreen passed. Fixed-node runs cannot be promoted: run again without --nodes before merging.")
    elif result["verdict"] == "PASS" and not args.candidate:
        print(f"\nMerge and promote:\n  git switch main; git merge --no-ff {branch}; "
              f"python tools/sprt.py promote <next version>")
    elif result["verdict"] != "PASS":
        print("Do not merge.")
    print("=" * 70)
    return 0 if result["verdict"] == "PASS" else 1


def cmd_promote(args):
    name = args.version
    if git("rev-parse", "--abbrev-ref", "HEAD") != "main":
        raise Abort("switch to main (with the passed branch merged) before promoting")
    if git("status", "--porcelain", "--", *SOURCES, "tools/baselines.json"):
        raise Abort("uncommitted changes: commit first")
    entries = registry()
    path = os.path.join(ROOT, "baselines", f"masquerade-{name}{EXE}")
    if any(b["name"] == name for b in entries) or os.path.exists(path) or git("tag", "-l", name):
        raise Abort(f"{name} already exists; baselines are never overwritten")

    print_now = fingerprint("HEAD")
    passed = None
    for f in glob.glob(os.path.join(RUNS, "*", "result.json")):
        with open(f, encoding="utf-8") as fh:
            r = json.load(fh)
        if (r["verdict"] == "PASS" and not r["harness_test"] and not r.get("nodes") and r["fingerprint"] == print_now
                and r["tc"] == r["base_tc"] and r["baseline"] == entries[-1]["name"]):
            passed = r
    if not passed:
        raise Abort(f"no PASSed SPRT run against {entries[-1]['name']} matches the engine sources on main")

    run_dir = new_run_dir("promote-" + name)
    built, compiler = build("HEAD", run_dir, "masquerade")
    nodes = sanity(built)
    if nodes != passed["bench"]:
        raise Abort(f"bench {nodes} differs from the tested build's {passed['bench']}")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    shutil.copyfile(built, path)
    os.chmod(path, stat.S_IREAD | stat.S_IEXEC)
    entries.append({"name": name, "commit": git("rev-parse", "HEAD"), "file": f"baselines/masquerade-{name}{EXE}",
                    "sha256": sha256(path), "bench": nodes, "compiler": compiler})
    with open(REGISTRY, "w", encoding="utf-8", newline="\n") as f:
        json.dump(entries, f, indent=2)
        f.write("\n")
    git("add", "tools/baselines.json")
    git("commit", "-m", f"Promote {name} to baseline (bench {nodes}, {passed['elo']} Elo in {passed['games']} games)")
    git("tag", "-a", name, "-m", f"Masquerade {name}: bench {nodes}")
    print(f"{name} is the new baseline: {path}")
    return 0


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "promote":
        ap = argparse.ArgumentParser(prog="sprt.py promote")
        ap.add_argument("version", help="for example v1.1")
        return cmd_promote(ap.parse_args(sys.argv[2:]))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--quick", action="store_true",
                    help="5+0.05, 7 games at once, elo1=20: a faster verdict for big changes")
    ap.add_argument("--tc", help="time control, seconds+increment (default 10+0.1)")
    ap.add_argument("--concurrency", type=int, help="games at once (default 4)")
    ap.add_argument("--elo0", type=float, default=0)
    ap.add_argument("--elo1", type=float, help="default 10; use 5 for small patches (about 4x more games)")
    ap.add_argument("--alpha", type=float, default=0.05)
    ap.add_argument("--beta", type=float, default=0.05)
    ap.add_argument("--threads", type=int, default=1, help="search threads for the candidate")
    ap.add_argument("--base-threads", type=int, default=1)
    ap.add_argument("--hash", type=int, default=64)
    ap.add_argument("--max-games", type=int, default=40000, help="stop as INCONCLUSIVE after this many")
    ap.add_argument("--seed", type=int, default=1, help="opening order")
    ap.add_argument("--base", help="baseline name (default: the newest one)")
    ap.add_argument("--base-tc", help="different time control for the baseline (harness self-test only)")
    ap.add_argument("--candidate", help="test this binary instead of building HEAD (harness self-test only)")
    ap.add_argument("--nodes", type=int,
                    help="fixed nodes per move instead of a clock: a fast screen that cannot be promoted")
    args = ap.parse_args()
    if args.nodes and (args.tc or args.base_tc or args.threads > 1 or args.base_threads > 1):
        ap.error("--nodes cannot be combined with --tc, --base-tc or more than one thread")
    if args.nodes and args.concurrency is None:
        args.concurrency = max(1, (os.cpu_count() or 2) - 1)
    for name, normal, quick in (("tc", "10+0.1", "5+0.05"), ("concurrency", 4, 7), ("elo1", 10, 20)):
        if getattr(args, name) is None:  # an explicit option always wins over the preset
            setattr(args, name, quick if args.quick else normal)
    return cmd_test(args)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Abort as e:
        print("ABORTED:", e)
        sys.exit(2)
