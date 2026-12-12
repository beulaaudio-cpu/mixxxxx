# A0 spike: beat / downbeat tracking on the DJ's own tracks. Benchmark only; not part of the project.
import glob, json, os, sys, time

import librosa
import numpy as np
import torch

torch.set_num_threads(4)  # approximate a weaker CPU

MUSIC = r"C:\Users\MainPC\Music"
OUT = os.path.join(os.path.dirname(__file__), "beats_results.json")

from beat_this.inference import File2Beats

t0 = time.time()
file2beats = File2Beats(device="cpu", dbn=False)
load_model_s = time.time() - t0
print("beat_this model ready in %.1fs" % load_model_s, flush=True)

results = []
for path in sorted(glob.glob(os.path.join(MUSIC, "*.mp3"))):
    name = os.path.basename(path)
    row = {"track": name}
    try:
        y, sr = librosa.load(path, sr=22050, mono=True)
        row["duration_s"] = round(len(y) / sr, 1)

        t = time.time()
        tempo, frames = librosa.beat.beat_track(y=y, sr=sr)
        row["librosa_s"] = round(time.time() - t, 2)
        row["librosa_bpm"] = round(float(np.atleast_1d(tempo)[0]), 1)

        t = time.time()
        beats, downbeats = file2beats(path)
        row["beat_this_s"] = round(time.time() - t, 2)
        beats = np.asarray(beats)
        downbeats = np.asarray(downbeats)
        row["beat_this_beats"] = int(len(beats))
        row["beat_this_downbeats"] = int(len(downbeats))
        if len(beats) > 2:
            ibi = np.diff(beats)
            row["beat_this_bpm"] = round(60.0 / float(np.median(ibi)), 1)
            row["beat_this_ibi_cv"] = round(float(np.std(ibi) / np.mean(ibi)), 4)  # steadiness
        if len(downbeats) > 2:
            bar = np.diff(downbeats)
            row["beats_per_bar"] = round(float(np.median(bar) / np.median(np.diff(beats))), 2)
        row["first_downbeat_s"] = round(float(downbeats[0]), 3) if len(downbeats) else None
        row["rtf_beat_this"] = round(row["beat_this_s"] / row["duration_s"], 3)
    except Exception as e:  # keep going, record the failure
        row["error"] = repr(e)
    print(json.dumps(row), flush=True)
    results.append(row)

with open(OUT, "w") as f:
    json.dump({"model_load_s": load_model_s, "threads": 4, "results": results}, f, indent=1)
print("saved", OUT)
