"""Trains the (768 -> 256) x 2 -> 1 SCReLU network on nnue/data/train.bin and writes a quantised .bin.

  nnue/.venv/Scripts/python.exe nnue/train.py --name net1 --epochs 40

The whole data set (28 bytes per position) sits in GPU memory and features are decoded there.
The target is the Stockfish score squashed to a win probability: sigmoid(cp / 400).
"""
import argparse
import math
import os
import time

import numpy as np
import torch

HERE = os.path.dirname(os.path.abspath(__file__))
HIDDEN, QA, QB, SCALE = 256, 255, 64, 400  # must match src/nnue.h
CLIP = 1.98  # keeps the quantised weights inside the int16 accumulator and int32 output sum

ap = argparse.ArgumentParser()
ap.add_argument("--name", default="net1")
ap.add_argument("--data", default=os.path.join(HERE, "data", "train.bin"))
ap.add_argument("--epochs", type=int, default=40)
ap.add_argument("--batch", type=int, default=16384)
ap.add_argument("--lr", type=float, default=1e-3)
args = ap.parse_args()

dev = "cuda"
torch.manual_seed(1)
raw = np.fromfile(args.data, dtype=np.uint8).reshape(-1, 28)
data = torch.from_numpy(raw).to(dev)
del raw
n = data.shape[0]
split = torch.randperm(n, device=dev)
n_val = n // 100
val_idx, train_idx = split[:n_val], split[n_val:]
del split
print(f"{n:,} positions, {n_val:,} held out; GPU memory {torch.cuda.memory_allocated() / 2**20:.0f} MB", flush=True)

shifts = torch.arange(8, device=dev, dtype=torch.uint8)
squares = torch.arange(64, device=dev)


def decode(rows):
    """Packed records -> side-to-move inputs, other side's inputs, target probability."""
    b = rows.shape[0]
    occ = ((rows[:, :8, None] >> shifts) & 1).reshape(b, 64).long()
    rank = (occ.cumsum(1) - 1).clamp(0, 31)
    nib = torch.stack((rows[:, 8:24] & 15, rows[:, 8:24] >> 4), 2).reshape(b, 32).long()
    piece = nib.gather(1, rank).clamp(0, 11)
    colour, kind = piece // 6, piece % 6
    stm = rows[:, 26].long()[:, None]
    score = (rows[:, 24].long() | (rows[:, 25].long() << 8))
    score = torch.where(score >= 32768, score - 65536, score).float()

    inputs = []
    for persp in (stm, 1 - stm):
        sq = torch.where(persp == 0, squares, squares ^ 56)
        idx = torch.where(colour == persp, 0, 384) + kind * 64 + sq
        idx = torch.where(occ > 0, idx, 768)  # empty squares go to a column that is dropped
        x = torch.zeros(b, 769, device=dev).scatter_(1, idx, 1.0)
        inputs.append(x[:, :768])
    return inputs[0], inputs[1], torch.sigmoid(score / SCALE)


class Net(torch.nn.Module):
    def __init__(self):
        super().__init__()
        self.ft = torch.nn.Linear(768, HIDDEN)
        self.out = torch.nn.Linear(2 * HIDDEN, 1)

    def forward(self, us, them):
        a = torch.cat((self.ft(us), self.ft(them)), 1).clamp(0, 1)
        return self.out(a * a).squeeze(1)  # in units of SCALE centipawns


net = Net().to(dev)
opt = torch.optim.AdamW(net.parameters(), lr=args.lr, weight_decay=0.01)
sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, args.epochs, eta_min=args.lr * 0.02)


@torch.no_grad()
def val_loss():
    total = 0.0
    for i in range(0, n_val, args.batch):
        us, them, t = decode(data[val_idx[i:i + args.batch]])
        total += ((torch.sigmoid(net(us, them)) - t) ** 2).sum().item()
    return total / n_val


def save():
    q = lambda t, s: np.round(t.detach().cpu().numpy() * s).astype("<i2")
    blob = np.concatenate([q(net.ft.weight.T, QA).ravel(), q(net.ft.bias, QA), q(net.out.weight[0], QB),
                           q(net.out.bias, QA * QB)])
    os.makedirs(os.path.join(HERE, "nets"), exist_ok=True)
    blob.tofile(os.path.join(HERE, "nets", args.name + ".bin"))


start = time.time()
for epoch in range(1, args.epochs + 1):
    perm = train_idx[torch.randperm(len(train_idx), device=dev)]
    total, batches = torch.zeros((), device=dev), 0
    for i in range(0, len(perm) - args.batch + 1, args.batch):
        us, them, t = decode(data[perm[i:i + args.batch]])
        loss = ((torch.sigmoid(net(us, them)) - t) ** 2).mean()
        opt.zero_grad(set_to_none=True)
        loss.backward()
        opt.step()
        with torch.no_grad():
            net.ft.weight.clamp_(-CLIP, CLIP)
            net.out.weight.clamp_(-CLIP, CLIP)
        total += loss.detach()
        batches += 1
    sched.step()
    print(f"epoch {epoch:3}/{args.epochs}  train {total.item() / batches:.6f}  validation {val_loss():.6f}  "
          f"({time.time() - start:.0f} s)", flush=True)
    save()
