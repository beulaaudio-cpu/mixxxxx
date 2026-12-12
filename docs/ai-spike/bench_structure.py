# A0 spike: classic (no neural net) structure detection on bar-synchronous features, using
# Beat This downbeats. Produces proposed mix-out / mix-in zones per track plus a picture.
import glob, json, os, time

import librosa
import numpy as np
import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import torch

torch.set_num_threads(4)
from beat_this.inference import File2Beats

HERE = os.path.dirname(__file__)
MUSIC = r"C:\Users\MainPC\Music"
PLOTS = os.path.join(HERE, "plots")
os.makedirs(PLOTS, exist_ok=True)

file2beats = File2Beats(device="cpu", dbn=False)
HOP = 512
SR = 22050

out = []
for path in sorted(glob.glob(os.path.join(MUSIC, "*.mp3"))):
    name = os.path.basename(path)
    t0 = time.time()
    y, sr = librosa.load(path, sr=SR, mono=True)
    beats, downbeats = file2beats(path)
    downbeats = np.asarray(downbeats)
    dur = len(y) / sr
    # bar boundaries = downbeats (+ the end)
    bounds = np.append(downbeats, dur)
    # frame features: log-mel (64), rms
    S = librosa.feature.melspectrogram(y=y, sr=sr, hop_length=HOP, n_mels=64)
    L = librosa.power_to_db(S, ref=np.max)
    rms = librosa.feature.rms(y=y, hop_length=HOP)[0]
    times = librosa.frames_to_time(np.arange(L.shape[1]), sr=sr, hop_length=HOP)

    # bar-synchronous mean features
    bar_feat, bar_rms = [], []
    for a, b in zip(bounds[:-1], bounds[1:]):
        m = (times >= a) & (times < b)
        if m.sum() == 0:
            continue
        bar_feat.append(L[:, m].mean(axis=1))
        bar_rms.append(rms[m].mean())
    bar_feat = np.array(bar_feat)
    bar_rms = np.array(bar_rms)
    n = len(bar_feat)

    # novelty from a self-similarity checkerboard kernel over bars
    X = (bar_feat - bar_feat.mean(0)) / (bar_feat.std(0) + 1e-6)
    D = np.linalg.norm(X[:, None, :] - X[None, :, :], axis=-1)
    Ssim = np.exp(-D / (np.median(D) + 1e-6))
    k = 4
    kern = np.ones((2 * k, 2 * k))
    kern[:k, k:] = -1
    kern[k:, :k] = -1
    nov = np.zeros(n)
    for i in range(k, n - k):
        nov[i] = (Ssim[i - k : i + k, i - k : i + k] * kern).sum()
    nov = np.clip(nov, 0, None)
    # peaks: boundaries of sections, at least 8 bars apart
    peaks = librosa.util.peak_pick(nov, pre_max=4, post_max=4, pre_avg=8, post_avg=8, delta=0.15 * nov.max(), wait=8)
    seg_bars = [0] + [int(p) for p in peaks] + [n]
    # classify each section loud/quiet by mean rms relative to the track
    thr = np.percentile(bar_rms, 50)
    sections = []
    for a, b in zip(seg_bars[:-1], seg_bars[1:]):
        if b - a < 2:
            continue
        loud = float(bar_rms[a:b].mean() > thr)
        sections.append({"start_bar": a, "end_bar": b, "start_s": round(float(bounds[a]), 1), "end_s": round(float(bounds[min(b, len(bounds) - 1)]), 1), "loud": bool(loud)})

    # mix-out candidate: start of the last quiet section, else last 16 bars; mix-in: first bar
    last = sections[-1] if sections else None
    mix_out_bar = last["start_bar"] if last and not last["loud"] and (n - last["start_bar"]) >= 8 else max(0, n - 16)
    first_loud = next((s for s in sections if s["loud"]), None)
    row = {
        "track": name,
        "bars": n,
        "seconds": round(time.time() - t0, 1),
        "sections": sections,
        "mix_out_bar": int(mix_out_bar),
        "mix_out_s": round(float(bounds[mix_out_bar]), 1),
        "first_drop_s": first_loud["start_s"] if first_loud else None,
    }
    out.append(row)
    print(json.dumps({k: row[k] for k in ("track", "bars", "seconds", "mix_out_s", "first_drop_s")}), flush=True)

    # picture: spectrogram, bar rms, novelty, section boundaries
    fig, ax = plt.subplots(3, 1, figsize=(14, 7), sharex=True, gridspec_kw={"height_ratios": [3, 1, 1]})
    ax[0].imshow(L, origin="lower", aspect="auto", extent=[0, dur, 0, 64], cmap="magma")
    ax[0].set_ylabel("mel")
    ax[0].set_title(name)
    ax[1].plot(times, rms, lw=0.6)
    ax[1].set_ylabel("loudness")
    ax[2].plot(bounds[: len(nov)], nov, lw=0.8)
    ax[2].set_ylabel("novelty")
    for s in sections:
        for a_ in ax:
            a_.axvline(s["start_s"], color="cyan", lw=0.8)
    for a_ in ax:
        a_.axvline(bounds[mix_out_bar], color="lime", lw=1.6, ls="--")
    ax[2].set_xlabel("seconds (cyan = section boundary, green = proposed mix-out)")
    plt.tight_layout()
    plt.savefig(os.path.join(PLOTS, os.path.splitext(name)[0] + ".png"), dpi=80)
    plt.close(fig)

with open(os.path.join(HERE, "structure_results.json"), "w") as f:
    json.dump(out, f, indent=1)
print("done")
