"""Checks the engine's network output and compares its scale with the handcrafted evaluation.

  python nnue/check.py nnue/nets/net1.bin [--scale X]

The engine (masquerade.exe) must have been built with this network. Reports (1) the largest difference
between the engine and the same integer arithmetic done here, and (2) the factor to multiply the output
by so the network's scores are on the handcrafted evaluation's scale, which the search margins expect.
"""
import argparse
import os
import re
import subprocess

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

ap = argparse.ArgumentParser()
ap.add_argument("net")
ap.add_argument("--scale", type=float, default=1.0, help="the factor export.py applied")
ap.add_argument("--positions", type=int, default=3000)
args = ap.parse_args()

net = np.fromfile(args.net, dtype="<i2").astype(np.int64)
ft = net[:768 * 256].reshape(768, 256)
bias = net[768 * 256:768 * 256 + 256]
outw = net[768 * 256 + 256:-1]
outb = net[-1]
if args.scale != 1.0:
    outw = np.round(outw * args.scale).astype(np.int64)
    outb = int(round(outb * args.scale))

records = np.fromfile(os.path.join(HERE, "data", "train.bin"),
                      dtype=np.dtype([("occ", "<u8"), ("pc", "u1", 16), ("score", "<i2"), ("stm", "u1"), ("pad", "u1")]))
sample = records[np.random.default_rng(5).choice(len(records), args.positions, replace=False)]


def decode(r):
    occ, out, i = int(r["occ"]), [], 0
    for sq in range(64):
        if occ >> sq & 1:
            out.append((sq, int(r["pc"][i // 2]) >> (4 * (i & 1)) & 15))
            i += 1
    return out


def fen(pieces, stm):
    board = dict(pieces)
    rows = []
    for rank in range(7, -1, -1):
        row, empty = "", 0
        for f in range(8):
            p = board.get(rank * 8 + f)
            if p is None:
                empty += 1
                continue
            row += (str(empty) if empty else "") + "PNBRQKpnbrqk"[p]
            empty = 0
        rows.append(row + (str(empty) if empty else ""))
    return "/".join(rows) + (" w" if stm == 0 else " b") + " - - 0 1"


def infer(pieces, stm):
    acc = []
    for persp in (stm, 1 - stm):
        idx = [(0 if p // 6 == persp else 384) + (p % 6) * 64 + (s if persp == 0 else s ^ 56) for s, p in pieces]
        acc.append(np.clip(bias + ft[idx].sum(0), 0, 255))
    x = np.concatenate(acc)
    total = int((x * outw * x).sum())
    q = abs(total) // 255 * (1 if total >= 0 else -1) + int(outb)  # C++ division truncates towards zero
    v = abs(q * 400) // (255 * 64) * (1 if q >= 0 else -1)
    return v if stm == 0 else -v  # White's view


script, expected = "", []
for r in sample:
    pieces, stm = decode(r), int(r["stm"])
    script += f"position fen {fen(pieces, stm)}\neval\n"
    expected.append(infer(pieces, stm))
out = subprocess.run([os.path.join(ROOT, "masquerade.exe")], input=script + "quit\n",
                     capture_output=True, text=True, timeout=600).stdout
hce = np.array([float(x) * 100 for x in re.findall(r"Final \(White's view, incl\. tempo\): ([+-][\d.]+)", out)])
nn = np.array([float(x) * 100 for x in re.findall(r"NNUE \(used by this mode, White's view\): ([+-][\d.]+)", out)])
assert len(hce) == len(nn) == len(sample), (len(hce), len(nn))
diff = np.abs(nn - np.array(expected))
print(f"engine vs reference: max difference {diff.max():.0f} cp over {len(sample)} positions")
m = np.abs(hce) < 600
print(f"median |score|: handcrafted {np.median(np.abs(hce[m])):.0f} cp, network {np.median(np.abs(nn[m])):.0f} cp")
print(f"correlation {np.corrcoef(hce[m], nn[m])[0, 1]:.2f}; scale factor to apply: "
      f"{args.scale * np.median(np.abs(hce[m])) / np.median(np.abs(nn[m])):.3f}")
