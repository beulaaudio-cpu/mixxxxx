# DJSharky - AI Automated DJ Software (a fork of Mixxx)
# Developer: Sanjay C
# AI-assisted code (Claude).
# Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
"""Trains TransitionNet: "how naturally does the sound after the join continue
the sound before it?"

Input: 8 bars x 10 waveform channels = the last 4 bars of the playing song, then
the first 4 bars of the song that comes in (per-bar loudness, low/mid/high
bands, brightness, onset density, tilt, loudness movement - the same numbers the
app computes from the audio).  Output: one score 0..1 (mean of the per-bar
outputs).

No hand-labelled DJ mixes exist for this library, so the network learns from the
songs themselves (self-supervised): bars that really follow each other inside a
song are the positives; bars joined from another song or from far away in the
same song are the negatives.  At run time the planner asks it to rank candidate
entry points.

    python train_transition.py --features <dir with track_*.sdjf> --out ../../res/smartdj/transition.sdjm
"""
import argparse
import glob
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import train_mixnet as mn  # noqa: E402  (reader / writer of the shared formats)

CH = 10          # audio channels used (LoudMean .. LoudStd)
WIN = 4          # bars on each side of the join
LAYERS = [(CH, 24, 3, 1, 1), (24, 24, 3, 2, 1), (24, 1, 1, 1, 2)]


def load(folder):
    songs = []
    for p in sorted(glob.glob(os.path.join(folder, "track_*.sdjf"))):
        try:
            s = mn.read_sdjf(p)
        except Exception:
            continue
        if s["bars"] >= 4 * WIN + 8:
            songs.append(s["x"][:, :CH].copy())
    return songs


def make_pairs(songs, n, rng):
    X, y = [], []
    k = len(songs)
    while len(X) < n:
        i = rng.integers(k)
        a = songs[i]
        t = rng.integers(WIN, len(a) - WIN + 1)
        before = a[t - WIN:t]
        r = rng.random()
        if r < 0.5:                       # real continuation
            after, label = a[t:t + WIN], 1.0
        elif r < 0.8:                     # another song
            j = rng.integers(k)
            if j == i:
                continue
            b = songs[j]
            u = rng.integers(0, len(b) - WIN + 1)
            after, label = b[u:u + WIN], 0.0
        else:                             # same song, far away
            u = rng.integers(0, len(a) - WIN + 1)
            if abs(u - t) < 12:
                continue
            after, label = a[u:u + WIN], 0.0
        X.append(np.concatenate([before, after], 0))
        y.append(label)
    return np.stack(X).astype(np.float32), np.array(y, dtype=np.float32)


def auc(scores, labels):
    order = np.argsort(scores)
    ranks = np.empty(len(scores))
    ranks[order] = np.arange(len(scores))
    pos = labels > 0.5
    n1, n0 = pos.sum(), (~pos).sum()
    return (ranks[pos].sum() - n1 * (n1 - 1) / 2) / (n1 * n0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--features", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--samples", type=int, default=40000)
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    import torch
    import torch.nn as nn

    rng = np.random.default_rng(a.seed)
    songs = load(a.features)
    if len(songs) < 20:
        sys.exit("need at least 20 analyzed songs, found %d" % len(songs))
    idx = rng.permutation(len(songs))
    cut = int(len(songs) * 0.8)
    train_songs = [songs[i] for i in idx[:cut]]
    test_songs = [songs[i] for i in idx[cut:]]
    Xtr, ytr = make_pairs(train_songs, a.samples, rng)
    Xte, yte = make_pairs(test_songs, 6000, rng)
    mean = Xtr.reshape(-1, CH).mean(0)
    std = Xtr.reshape(-1, CH).std(0) + 1e-6

    torch.manual_seed(a.seed)
    convs = nn.ModuleList([nn.Conv1d(i, o, k, dilation=d, padding=d * (k // 2)) for (i, o, k, d, _a) in LAYERS])

    def fwd(x):  # x [B, 8, CH] raw -> [B] score
        x = (x - torch.tensor(mean)) / torch.tensor(std)
        x = x.transpose(1, 2)
        for c, (_i, _o, _k, _d, act) in zip(convs, LAYERS):
            x = c(x)
            if act == 1:
                x = x.relu()
        return torch.sigmoid(x).mean(dim=(1, 2))

    opt = torch.optim.Adam(convs.parameters(), lr=3e-3)
    Xt, yt = torch.tensor(Xtr), torch.tensor(ytr)
    Xv, yv = torch.tensor(Xte), torch.tensor(yte)
    for ep in range(a.epochs):
        perm = torch.randperm(len(Xt))
        for s in range(0, len(Xt), 256):
            b = perm[s:s + 256]
            loss = nn.functional.binary_cross_entropy(fwd(Xt[b]).clamp(1e-5, 1 - 1e-5), yt[b])
            opt.zero_grad()
            loss.backward()
            opt.step()
        if ep % 10 == 9 or ep == a.epochs - 1:
            with torch.no_grad():
                sc = fwd(Xv).numpy()
            print("epoch %d  loss %.3f  held-out accuracy %.3f  AUC %.3f" %
                  (ep + 1, loss.item(), ((sc > 0.5) == (yte > 0.5)).mean(), auc(sc, yte)))

    layers = []
    for c, (i, o, k, d, act) in zip(convs, LAYERS):
        layers.append({"in": i, "out": o, "kernel": k, "dilation": d, "act": act,
                       "w": c.weight.detach().numpy(), "b": c.bias.detach().numpy()})
    mn.write_sdjm(a.out, mean, std, layers)
    print("trained on %d songs, tested on %d held-out songs; wrote %s" % (len(train_songs), len(test_songs), a.out))


if __name__ == "__main__":
    main()
