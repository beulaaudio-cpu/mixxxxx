#!/usr/bin/env python3
# DJSharky - AI Automated DJ Software (a fork of Mixxx)
# Developer: Sanjay C
# AI-assisted code (Claude).
# Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
"""Trains MixNet-Tiny and writes the .sdjm file the app loads.

Needs Python 3 with numpy and torch, on a development machine only. The DJ's
laptop never runs Python: it only reads the .sdjm file (src/library/autodj/
smartdjnn.cpp).

Input: .sdjf feature files written by the analyzer (one per analyzed song, in
<Mixxx settings folder>/smartdj/features/). Each holds one row of numbers per
bar and the bars the rule-based cue generator picked (the weak "teacher"
labels). Later, files with the DJ's own Accept / Shift / Reject corrections can
be mixed in the same way.

Usage:
    python train_mixnet.py --features DIR --out mixnet.sdjm [--epochs 300] [--loo]
    python train_mixnet.py --golden DIR        # writes test files for the C++ tests

The constants below MUST match src/library/autodj/smartdjfeatures.h.
"""
import argparse
import glob
import math
import os
import struct
import sys

import numpy as np

# ---- contract with the C++ side (smartdjfeatures.h) -------------------------
AUDIO_CHANNELS = 16
MOODS = 4
GENRES = 10
STAGES = 4
COND_CHANNELS = MOODS + 1 + GENRES + STAGES  # 19
INPUT_CHANNELS = AUDIO_CHANNELS + COND_CHANNELS  # 35
CLASSES = 6  # drop, breakdown, drop2, mix_out, mix_in, middle
CLASS_NAMES = ["drop", "breakdown", "drop2", "mix_out", "mix_in", "middle"]
FEATURE_VERSION = 1

# network: (in, out, kernel, dilation, activation) with 0 none, 1 relu, 2 sigmoid, 3 tanh
HIDDEN = 32
LAYERS = [
    (INPUT_CHANNELS, HIDDEN, 5, 1, 1),
    (HIDDEN, HIDDEN, 5, 2, 1),
    (HIDDEN, HIDDEN, 5, 4, 1),
    (HIDDEN, CLASSES, 1, 1, 2),
]


# ---- .sdjf reader ------------------------------------------------------------
def read_sdjf(path):
    data = open(path, "rb").read()
    if len(data) < 28 or data[:4] != b"SDJF":
        raise ValueError("not an SDJF file: %s" % path)
    version, channels, bars = struct.unpack_from("<III", data, 4)
    first, bar_seconds = struct.unpack_from("<ff", data, 16)
    (class_count,) = struct.unpack_from("<I", data, 24)
    if version != FEATURE_VERSION or channels != AUDIO_CHANNELS or class_count != CLASSES:
        raise ValueError("feature file does not match this trainer: %s" % path)
    teacher = struct.unpack_from("<%di" % class_count, data, 28)
    offset = 28 + 4 * class_count
    expected = bars * channels * 4
    if len(data) - offset != expected:
        raise ValueError("wrong size: %s" % path)
    values = np.frombuffer(data, dtype="<f4", count=bars * channels, offset=offset)
    return {
        "path": path,
        "bars": bars,
        "first": first,
        "bar_seconds": bar_seconds,
        "teacher": list(teacher),
        "x": values.reshape(bars, channels).astype(np.float32).copy(),
    }


# ---- model input / targets -------------------------------------------------
def conditioning(mood, nudge, genre, stage):
    c = np.zeros(COND_CHANNELS, dtype=np.float32)
    c[mood] = 1.0
    c[MOODS] = nudge
    c[MOODS + 1 + genre] = 1.0
    c[MOODS + 1 + GENRES + stage] = 1.0
    return c


def model_input(x, cond):
    return np.concatenate([x, np.tile(cond, (x.shape[0], 1))], axis=1)


def make_targets(song, sigma=1.0):
    """Soft per-bar targets (a small bump around each labelled bar) and a mask
    that is 0 for classes the teacher did not label (unknown, not 'absent')."""
    n = song["bars"]
    y = np.zeros((n, CLASSES), dtype=np.float32)
    mask = np.zeros(CLASSES, dtype=np.float32)
    idx = np.arange(n, dtype=np.float32)
    for k, bar in enumerate(song["teacher"]):
        if bar >= 0:
            mask[k] = 1.0
            y[:, k] = np.exp(-0.5 * ((idx - bar) / sigma) ** 2)
    return y, mask


# ---- numpy reference forward (reads the exported file) ---------------------
def write_sdjm(path, mean, std, layers):
    """layers: list of dict(in, out, kernel, dilation, act, w[out,in,k], b[out])."""
    out = bytearray()
    out += b"SDJM"
    out += struct.pack("<II", 1, len(mean))
    out += np.asarray(mean, dtype="<f4").tobytes()
    out += np.asarray(std, dtype="<f4").tobytes()
    out += struct.pack("<I", len(layers))
    for l in layers:
        out += struct.pack("<IIIII", l["in"], l["out"], l["kernel"], l["dilation"], l["act"])
        out += np.ascontiguousarray(l["w"], dtype="<f4").tobytes()  # [out][in][k]
        out += np.asarray(l["b"], dtype="<f4").tobytes()
    open(path, "wb").write(bytes(out))


def read_sdjm(path):
    data = open(path, "rb").read()
    assert data[:4] == b"SDJM", "bad magic"
    version, in_ch = struct.unpack_from("<II", data, 4)
    assert version == 1
    pos = 12
    mean = np.frombuffer(data, "<f4", in_ch, pos)
    pos += 4 * in_ch
    std = np.frombuffer(data, "<f4", in_ch, pos)
    pos += 4 * in_ch
    (n_layers,) = struct.unpack_from("<I", data, pos)
    pos += 4
    layers = []
    for _ in range(n_layers):
        i, o, k, d, a = struct.unpack_from("<IIIII", data, pos)
        pos += 20
        w = np.frombuffer(data, "<f4", o * i * k, pos).reshape(o, i, k)
        pos += 4 * o * i * k
        b = np.frombuffer(data, "<f4", o, pos)
        pos += 4 * o
        layers.append({"in": i, "out": o, "kernel": k, "dilation": d, "act": a, "w": w, "b": b})
    assert pos == len(data), "trailing bytes"
    return mean, std, layers


def numpy_forward(mean, std, layers, x):
    cur = (x - mean) / std
    steps = cur.shape[0]
    for l in layers:
        half = l["kernel"] // 2
        nxt = np.zeros((steps, l["out"]), dtype=np.float64)
        for t in range(steps):
            acc = l["b"].astype(np.float64).copy()
            for k in range(l["kernel"]):
                tt = t + (k - half) * l["dilation"]
                if 0 <= tt < steps:
                    acc += l["w"][:, :, k].astype(np.float64) @ cur[tt].astype(np.float64)
            nxt[t] = acc
        if l["act"] == 1:
            nxt = np.maximum(nxt, 0)
        elif l["act"] == 2:
            nxt = 1.0 / (1.0 + np.exp(-nxt))
        elif l["act"] == 3:
            nxt = np.tanh(nxt)
        cur = nxt
    return cur


# ---- torch model ------------------------------------------------------------
def build_torch_model():
    import torch.nn as nn

    class Net(nn.Module):
        def __init__(self):
            super().__init__()
            self.convs = nn.ModuleList()
            for (i, o, k, d, _a) in LAYERS:
                self.convs.append(nn.Conv1d(i, o, k, dilation=d, padding=d * (k // 2)))

        def forward(self, x):  # x: [batch, channels, bars] -> logits [batch, classes, bars]
            for conv, (_i, _o, _k, _d, act) in zip(self.convs, LAYERS):
                x = conv(x)
                if act == 1:
                    x = x.relu()
                elif act == 3:
                    x = x.tanh()
                # the final sigmoid (act == 2) is applied by the loss / at inference
            return x

    return Net()


def export_torch(net, mean, std, path):
    layers = []
    for conv, (i, o, k, d, a) in zip(net.convs, LAYERS):
        layers.append({
            "in": i, "out": o, "kernel": k, "dilation": d, "act": a,
            "w": conv.weight.detach().cpu().numpy(),  # [out][in][k]
            "b": conv.bias.detach().cpu().numpy(),
        })
    write_sdjm(path, mean, std, layers)


def train(songs, epochs, seed, lr=3e-3, verbose=True):
    import torch
    import torch.nn.functional as F

    torch.manual_seed(seed)
    rng = np.random.default_rng(seed)
    net = build_torch_model()
    opt = torch.optim.AdamW(net.parameters(), lr=lr, weight_decay=1e-3)

    # per-channel normalisation of the audio channels from the training songs
    allx = np.concatenate([s["x"] for s in songs], axis=0)
    mean = np.zeros(INPUT_CHANNELS, dtype=np.float32)
    std = np.ones(INPUT_CHANNELS, dtype=np.float32)
    mean[:AUDIO_CHANNELS] = allx.mean(axis=0)
    std[:AUDIO_CHANNELS] = np.maximum(allx.std(axis=0), 1e-3)

    targets = [make_targets(s) for s in songs]
    pos_weight = torch.tensor(15.0)  # cue bars are rare
    for epoch in range(epochs):
        order = rng.permutation(len(songs))
        total = 0.0
        for si in order:
            s = songs[si]
            y, mask = targets[si]
            # the DJ's choices are random here: the weak labels do not depend on
            # them, so the model learns to ignore them until real feedback exists
            cond = conditioning(int(rng.integers(MOODS)), float(rng.uniform(-1, 1)),
                                int(rng.integers(GENRES)), int(rng.integers(STAGES)))
            x = model_input(s["x"], cond)
            x[:, :AUDIO_CHANNELS] *= rng.uniform(0.95, 1.05, AUDIO_CHANNELS).astype(np.float32)
            x[:, :AUDIO_CHANNELS] += rng.normal(0, 0.01, (x.shape[0], AUDIO_CHANNELS)).astype(np.float32)
            xt = torch.from_numpy(((x - mean) / std).T.copy()).unsqueeze(0)
            yt = torch.from_numpy(y.T.copy()).unsqueeze(0)
            mt = torch.from_numpy(mask).view(1, CLASSES, 1)
            logits = net(xt)
            loss = F.binary_cross_entropy_with_logits(logits, yt, pos_weight=pos_weight, reduction="none")
            loss = (loss * mt).sum() / (mt.sum() * logits.shape[-1] + 1e-9)
            opt.zero_grad()
            loss.backward()
            opt.step()
            total += float(loss)
        if verbose and (epoch % 50 == 0 or epoch == epochs - 1):
            print("epoch %4d  loss %.4f" % (epoch, total / len(songs)))
    return net, mean, std


def predict(net, mean, std, song, cond=None):
    import torch

    if cond is None:
        cond = conditioning(1, 0.0, 0, 0)
    x = model_input(song["x"], cond)
    xt = torch.from_numpy(((x - mean) / std).T.copy()).unsqueeze(0)
    with torch.no_grad():
        return torch.sigmoid(net(xt))[0].numpy().T  # [bars, classes]


def evaluate(net, mean, std, songs, label):
    """How far (in bars) the model's strongest bar is from the teacher's bar."""
    errors = {k: [] for k in range(CLASSES)}
    for s in songs:
        p = predict(net, mean, std, s)
        for k, bar in enumerate(s["teacher"]):
            if bar >= 0:
                errors[k].append(abs(int(np.argmax(p[:, k])) - bar))
    print("-- %s: bars between the model's best bar and the teacher's bar" % label)
    for k in range(CLASSES):
        e = errors[k]
        if e:
            print("   %-9s n=%d  exact %.0f%%  within 1 bar %.0f%%  within 4 bars %.0f%%  median %.1f" % (
                CLASS_NAMES[k], len(e),
                100 * np.mean([x == 0 for x in e]), 100 * np.mean([x <= 1 for x in e]),
                100 * np.mean([x <= 4 for x in e]), float(np.median(e))))


# ---- golden files for the C++ tests ----------------------------------------
def write_golden(folder):
    """A seeded random model plus an input and the numpy output, so the C++
    reader and forward pass can be checked against an independent writer."""
    os.makedirs(folder, exist_ok=True)
    rng = np.random.default_rng(1234)
    in_ch = 7
    spec = [(in_ch, 5, 3, 1, 1), (5, 5, 3, 2, 3), (5, 3, 1, 1, 2)]
    layers = []
    for (i, o, k, d, a) in spec:
        layers.append({"in": i, "out": o, "kernel": k, "dilation": d, "act": a,
                       "w": rng.normal(0, 0.5, (o, i, k)).astype(np.float32),
                       "b": rng.normal(0, 0.2, o).astype(np.float32)})
    mean = rng.normal(0, 0.3, in_ch).astype(np.float32)
    std = rng.uniform(0.5, 1.5, in_ch).astype(np.float32)
    write_sdjm(os.path.join(folder, "golden.sdjm"), mean, std, layers)
    steps = 11
    x = rng.normal(0, 1, (steps, in_ch)).astype(np.float32)
    y = numpy_forward(mean, std, layers, x)
    with open(os.path.join(folder, "golden_io.txt"), "w") as f:
        f.write("%d %d %d\n" % (steps, in_ch, y.shape[1]))
        f.write(" ".join("%.9g" % v for v in x.reshape(-1)) + "\n")
        f.write(" ".join("%.9g" % v for v in y.reshape(-1)) + "\n")
    print("wrote golden files to", folder)


# ---- main -------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--features", help="folder with .sdjf files")
    ap.add_argument("--out", help="where to write the .sdjm model")
    ap.add_argument("--epochs", type=int, default=300)
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--loo", action="store_true", help="leave-one-song-out check before the final training")
    ap.add_argument("--golden", help="write golden test files for the C++ tests to this folder and exit")
    args = ap.parse_args()

    if args.golden:
        write_golden(args.golden)
        return 0
    if not args.features or not args.out:
        ap.error("--features and --out are required")

    songs = []
    for p in sorted(glob.glob(os.path.join(args.features, "*.sdjf"))):
        try:
            s = read_sdjf(p)
        except ValueError as e:
            print("skipping:", e)
            continue
        if all(b < 0 for b in s["teacher"]):
            print("skipping (no teacher labels):", os.path.basename(p))
            continue
        songs.append(s)
    print("%d songs with labels" % len(songs))
    if len(songs) < 2:
        print("need at least 2 labelled songs", file=sys.stderr)
        return 1

    if args.loo and len(songs) >= 3:
        held_out = []
        for i in range(len(songs)):
            net, mean, std = train(songs[:i] + songs[i + 1:], args.epochs, args.seed, verbose=False)
            held_out.append((net, mean, std, songs[i]))
        # evaluate each held-out song with the model that never saw it
        errors = {k: [] for k in range(CLASSES)}
        for (net, mean, std, s) in held_out:
            p = predict(net, mean, std, s)
            for k, bar in enumerate(s["teacher"]):
                if bar >= 0:
                    errors[k].append(abs(int(np.argmax(p[:, k])) - bar))
        print("-- leave-one-song-out (songs the model never saw), bars from the teacher's bar")
        for k in range(CLASSES):
            e = errors[k]
            if e:
                print("   %-9s n=%d  within 1 bar %.0f%%  within 4 bars %.0f%%  median %.1f" % (
                    CLASS_NAMES[k], len(e), 100 * np.mean([x <= 1 for x in e]),
                    100 * np.mean([x <= 4 for x in e]), float(np.median(e))))

    net, mean, std = train(songs, args.epochs, args.seed)
    evaluate(net, mean, std, songs, "training songs")
    export_torch(net, mean, std, args.out)

    # the exported file must give the same numbers as the trained network
    m, s_, layers = read_sdjm(args.out)
    song = songs[0]
    cond = conditioning(1, 0.0, 0, 0)
    ref = numpy_forward(m, s_, layers, model_input(song["x"], cond))
    got = predict(net, mean, std, song, cond)
    diff = float(np.max(np.abs(ref - got)))
    print("export check: max difference between the file and the trained network = %.2e" % diff)
    if diff > 1e-3:
        print("EXPORT MISMATCH", file=sys.stderr)
        return 2
    print("wrote %s (%d bytes)" % (args.out, os.path.getsize(args.out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
