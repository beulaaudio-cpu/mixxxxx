#!/usr/bin/env python3
# DJSharky - AI Automated DJ Software (a fork of Mixxx)
# Developer: Sanjay C
# AI-assisted code (Claude).
# Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
"""Trains the DJ Agent's neural text model and writes res/smartdj/intent.sdjm.

A tiny character-level convolutional network (the same .sdjm format and C++
runtime as MixNet-Tiny) reads a request in English, Tanglish or Tamil script and
says which things were asked: the intent (mood, genre, energy, next song, search,
mix length, stage, help) and which mood / genre / stage. It tolerates typos.

The training sentences are GENERATED from templates and word lists below, so the
model is only as good as those lists: it is not a general language model. Add
phrases to the lists and retrain to teach it more.

Usage: python train_intent.py --out res/smartdj/intent.sdjm [--epochs 40]
"""
import argparse
import random
import struct
import sys

import numpy as np

# ---- the contract with src/library/autodj/smartdjneuralintent.h --------------
MAX_LEN = 64
VOCAB = 95 + 128 + 1   # printable ASCII 32..126 (95), each Tamil-block letter (128), one bucket for anything else
TAMIL_BASE = 95
OTHER_BUCKET = 95 + 128
INTENTS = ["mood", "genre", "clear_genres", "energy_up", "energy_down", "stage", "search",
           "suggest", "mix_quick", "mix_medium", "mix_full", "help"]
MOODS = ["warmup", "build", "peak", "cooldown"]
GENRES = ["kuthu", "tamilbeat", "gaana", "folk", "melody", "retro", "remix", "rap", "devotional"]
STAGES = ["dancefloor", "wedding", "procession", "stageshow"]
LABELS = INTENTS + ["m_" + m for m in MOODS] + ["g_" + g for g in GENRES] + ["s_" + s for s in STAGES]
OUT = len(LABELS)       # 29

# ---- word lists (edit and retrain to teach new phrases) ---------------------
MOOD_WORDS = {
    "warmup": ["warm up", "warmup", "opening", "start slow", "arambam", "வார்ம்அப்"],
    "build": ["build", "build up", "buildup", "climb", "பில்ட்", "mella ethu"],
    "peak": ["peak", "top", "full fire", "fire", "mass", "uchcham", "ucham", "உச்சம்", "peak time"],
    "cooldown": ["cool down", "cooldown", "relax", "calm", "mella", "கூல்", "slow it down mood"],
}
GENRE_WORDS = {
    "kuthu": ["kuthu", "koothu", "kuththu", "kutthu", "குத்து", "kuthu songs"],
    "tamilbeat": ["tamil beat", "beat", "beatu", "mass beat", "பீட்"],
    "gaana": ["gaana", "gana", "gaana songs", "கானா"],
    "folk": ["folk", "naatupura", "nattupura", "நாட்டுப்புற", "village songs"],
    "melody": ["melody", "melodi", "melodies", "slow songs", "மெலடி"],
    "retro": ["retro", "old songs", "oldies", "pazhaya paattu", "palaiya", "பழைய", "ரெட்ரோ"],
    "remix": ["remix", "edm", "club mix songs", "ரீமிக்ஸ்"],
    "rap": ["rap", "hip hop", "ராப்"],
    "devotional": ["devotional", "bakthi", "bhakti", "bajan", "பக்தி"],
}
STAGE_WORDS = {
    "dancefloor": ["dance floor", "floor", "club"],
    "wedding": ["wedding", "kalyanam", "marriage", "கல்யாணம்"],
    "procession": ["procession", "oorvalam", "ooravalam", "ஊர்வலம்"],
    "stageshow": ["stage show", "stage", "concert", "ஸ்டேஜ்"],
}
ENERGY_UP = ["energy up", "more energy", "jasthi pannu", "energy jasthi", "athigam", "faster", "boost it",
             "ஜாஸ்தி", "energy atigam pannu", "thookku"]
ENERGY_DOWN = ["energy down", "less energy", "kammi pannu", "energy kammi", "korai", "lower it",
               "கம்மி", "குறை", "energy korai pannu"]
SUGGEST = ["next song", "next", "suggest", "what next", "adutha paattu", "adutha song", "enna podalam",
           "recommend", "அடுத்த பாட்டு", "next paatu"]
CLEAR = ["all genres", "any genre", "clear genres", "reset genres", "ellam", "all songs"]
HELP = ["help", "what can you do", "udavi", "help me", "enna seyya mudiyum", "உதவி", "?"]
MIX = {
    "mix_quick": ["quick mix", "short mix", "seekiram mix", "quick blend", "cut mix", "சீக்கிரம் mix"],
    "mix_medium": ["medium mix", "normal mix", "medium blend", "madhyam mix"],
    "mix_full": ["full mix", "long mix", "natural mix", "full blend", "முழு mix"],
}
SEARCH_VERBS = ["play", "search", "find", "load", "put on", "podu", "poduga", "play pannu", "போடு"]
TITLE_WORDS = ["vaathi", "coming", "arabic", "kuthu", "singari", "bindaas", "ooroda", "oththa", "don", "master",
               "jailer", "kaavaalaa", "hukum", "ala", "bolelo", "oorum", "blood", "putaapu", "gang", "leo",
               "badass", "naa", "ready", "thalapathy", "anirudh", "rahman", "ilayaraja", "vijay", "dhanush",
               "mersal", "aalaporan", "thamizhan", "love", "dance", "mass", "marana", "rowdy", "baby",
               "kolaveri", "why", "this", "di", "en", "nenjil", "kadhal", "rasaali", "vaa", "vaathi raid"]
FILLERS = ["", "", "", "please", "oru", "bro", "da", "anna", "now", "pannunga", "sir", "konjam"]


def typo(s, rng, p=0.25):
    """Random typing mistakes so the model learns to tolerate them."""
    if rng.random() > p or len(s) < 4:
        return s
    chars = list(s)
    i = rng.randrange(1, len(chars) - 1)
    kind = rng.randrange(3)
    if kind == 0:
        del chars[i]
    elif kind == 1:
        chars[i], chars[i - 1] = chars[i - 1], chars[i]
    else:
        chars.insert(i, chars[i])
    return "".join(chars)


def sample(rng):
    """One request: its text and its multi-hot labels."""
    labels = set()
    parts = []
    n_things = rng.choices([1, 2, 3], weights=[6, 3, 1])[0]
    kinds = rng.sample(["mood", "genre", "energy", "stage", "suggest", "mix", "search", "clear", "help"], n_things)
    if "help" in kinds or "search" in kinds:
        kinds = [kinds[0]]  # these stand alone
    for k in kinds:
        if k == "mood":
            m = rng.choice(MOODS)
            parts.append(rng.choice(MOOD_WORDS[m]) + rng.choice([" mood", "", " ah", ""]))
            labels |= {"mood", "m_" + m}
        elif k == "genre":
            g = rng.choice(GENRES)
            parts.append(rng.choice(GENRE_WORDS[g]))
            labels |= {"genre", "g_" + g}
        elif k == "energy":
            if rng.random() < 0.5:
                parts.append(rng.choice(ENERGY_UP))
                labels.add("energy_up")
            else:
                parts.append(rng.choice(ENERGY_DOWN))
                labels.add("energy_down")
        elif k == "stage":
            s = rng.choice(STAGES)
            parts.append(rng.choice(STAGE_WORDS[s]))
            labels |= {"stage", "s_" + s}
        elif k == "suggest":
            parts.append(rng.choice(SUGGEST))
            labels.add("suggest")
        elif k == "mix":
            m = rng.choice(list(MIX))
            parts.append(rng.choice(MIX[m]))
            labels.add(m)
        elif k == "clear":
            parts.append(rng.choice(CLEAR))
            labels.add("clear_genres")
        elif k == "search":
            title = " ".join(rng.choice(TITLE_WORDS) for _ in range(rng.choice([2, 2, 3])))
            if rng.random() < 0.5:
                parts.append(rng.choice(SEARCH_VERBS) + " " + title)
            else:
                parts.append(title + " " + rng.choice(["podu", "poduga", "play pannu", "போடு"]))
            labels.add("search")
        elif k == "help":
            parts.append(rng.choice(HELP))
            labels.add("help")
    text = rng.choice([", ", " ", " and ", " + "]).join(parts)
    f = rng.choice(FILLERS)
    if f:
        text = text + " " + f if rng.random() < 0.5 else f + " " + text
    if rng.random() < 0.3:
        text = text.upper() if rng.random() < 0.3 else text.capitalize()
    return typo(text, rng), labels


def encode(text):
    """One-hot characters, shape [VOCAB, MAX_LEN] (must match the C++ encoder)."""
    x = np.zeros((VOCAB, MAX_LEN), dtype=np.float32)
    # the C++ side works on UTF-8 code points
    for i, ch in enumerate(text[:MAX_LEN]):
        c = ord(ch)
        if 32 <= c <= 126:
            x[c - 32, i] = 1.0
        elif 0x0B80 <= c <= 0x0BFF:
            x[TAMIL_BASE + (c - 0x0B80), i] = 1.0
        else:
            x[OTHER_BUCKET, i] = 1.0
    return x


def target(labels):
    y = np.zeros(OUT, dtype=np.float32)
    for l in labels:
        y[LABELS.index(l)] = 1.0
    return y


def write_sdjm(path, layers):
    out = bytearray(b"SDJM")
    out += struct.pack("<II", 1, VOCAB)
    out += np.zeros(VOCAB, "<f4").tobytes()
    out += np.ones(VOCAB, "<f4").tobytes()
    out += struct.pack("<I", len(layers))
    for (i, o, k, d, a, w, b) in layers:
        out += struct.pack("<IIIII", i, o, k, d, a)
        out += np.ascontiguousarray(w, "<f4").tobytes()
        out += np.asarray(b, "<f4").tobytes()
    open(path, "wb").write(bytes(out))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--seed", type=int, default=3)
    ap.add_argument("--n", type=int, default=24000)
    args = ap.parse_args()

    import torch
    import torch.nn as nn
    import torch.nn.functional as F

    torch.manual_seed(args.seed)
    rng = random.Random(args.seed)
    data = [sample(rng) for _ in range(args.n)]
    split = int(0.9 * len(data))
    X = np.stack([encode(t) for t, _ in data])
    Y = np.stack([target(l) for _, l in data])
    Xtr, Ytr, Xte, Yte = map(torch.from_numpy, (X[:split], Y[:split], X[split:], Y[split:]))

    spec = [(VOCAB, 64, 5, 1, 1), (64, 64, 5, 2, 1), (64, OUT, 1, 1, 2)]
    convs = nn.ModuleList([nn.Conv1d(i, o, k, dilation=d, padding=d * (k // 2)) for (i, o, k, d, _a) in spec])
    for c in convs:
        nn.init.kaiming_uniform_(c.weight, a=5 ** 0.5)
    with torch.no_grad():
        convs[-1].bias.fill_(-2.0)  # start by saying "not asked", like most labels

    def forward(x):
        for c, (_i, _o, _k, _d, a) in zip(convs, spec):
            x = c(x)
            if a == 1:
                x = x.relu()
        return x.max(dim=2).values  # logits: strongest evidence anywhere in the text

    opt = torch.optim.AdamW(convs.parameters(), lr=1e-3, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=args.epochs)
    for epoch in range(args.epochs):
        perm = torch.randperm(Xtr.shape[0])
        total = 0.0
        for i in range(0, len(perm), 128):
            idx = perm[i:i + 128]
            loss = F.binary_cross_entropy_with_logits(forward(Xtr[idx]), Ytr[idx])
            opt.zero_grad()
            loss.backward()
            opt.step()
            total += float(loss.detach()) * len(idx)
        sched.step()
        if epoch % 10 == 0 or epoch == args.epochs - 1:
            print("epoch %2d loss %.4f" % (epoch, total / len(perm)))

    with torch.no_grad():
        pred = (torch.sigmoid(forward(Xte)) > 0.5).float()
    exact = float((pred == Yte).all(dim=1).float().mean())
    per_label = (pred == Yte).float().mean(dim=0)
    print("held-out requests: every label right in %.1f%% of requests; per-label accuracy min %.3f (%s)" % (
        100 * exact, float(per_label.min()), LABELS[int(per_label.argmin())]))

    layers = []
    for c, (i, o, k, d, a) in zip(convs, spec):
        layers.append((i, o, k, d, a, c.weight.detach().numpy(), c.bias.detach().numpy()))
    write_sdjm(args.out, layers)
    print("wrote", args.out)

    # golden examples for the C++ test: text and the labels the network says
    for text in ["peak mood, kuthu, energy up", "next oru kuthu podu", "play vaathi coming", "kammi pannu",
                 "pekk kuthu", "குத்து", "quick mix", "help"]:
        x = torch.from_numpy(encode(text)).unsqueeze(0)
        with torch.no_grad():
            p = torch.sigmoid(forward(x))[0]
        print(ascii(text), "->", [LABELS[i] for i in range(OUT) if p[i] > 0.5])
    return 0


if __name__ == "__main__":
    sys.exit(main())
