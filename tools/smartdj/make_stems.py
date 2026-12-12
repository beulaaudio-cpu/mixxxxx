# DJSharky - AI Automated DJ Software (a fork of Mixxx)
# Developer: Sanjay C
# AI-assisted code (Claude).
# Based on Mixxx (https://github.com/mixxxdj/mixxx), GPL-2.0-or-later.
"""Splits songs into stems (drums, bass, melody, vocals) with Demucs (htdemucs)
and writes a Native-Instruments style ".stem.mp4" that Mixxx plays natively with
one volume / mute per stem.  It also writes a per-bar "vocal energy" file that
the AI uses to know where the singing is (so a loop bridge can pick bars with
NO vocals).

    python make_stems.py --ffmpeg <ffmpeg.exe> --out <folder> --settings <Mixxx settings dir> \
        --song <track_id>=<path to the song> [--song ...]

Runs on the CPU at roughly real time (3-4 minutes per song on a mid-range PC).
Existing outputs are skipped, so it can be stopped and started again.
"""
import argparse
import json
import os
import struct
import subprocess
import sys
import tempfile

import numpy as np
import soundfile as sf
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import train_mixnet as mn  # noqa: E402  (.sdjf reader)

STEMS = ["drums", "bass", "other", "vocals"]
NAMES = {"drums": "Drums", "bass": "Bass", "other": "Melody", "vocals": "Vocals"}
COLORS = {"drums": "#009E73", "bass": "#D55E00", "other": "#CC79A7", "vocals": "#56B4E9"}


def separate(path, model, device="cpu"):
    from demucs.apply import apply_model
    wav, sr = sf.read(path, dtype="float32", always_2d=True)  # frames x channels
    wav = wav.T
    if wav.shape[0] == 1:
        wav = np.repeat(wav, 2, axis=0)
    wav = wav[:2]
    if sr != model.samplerate:
        import torchaudio
        wav = torchaudio.functional.resample(torch.from_numpy(wav), sr, model.samplerate).numpy()
    x = torch.from_numpy(wav)
    ref = x.mean(0)
    x = (x - ref.mean()) / (ref.std() + 1e-8)
    with torch.no_grad():
        out = apply_model(model, x[None], device=device, split=True, overlap=0.25, progress=False)[0]
    out = out * (ref.std() + 1e-8) + ref.mean()
    return {name: out[i].numpy() for i, name in enumerate(model.sources)}, model.samplerate


def box(kind, payload):
    return struct.pack(">I", 8 + len(payload)) + kind + payload


def add_stem_manifest(mp4_path):
    """Adds moov/udta/stem (the manifest Mixxx looks for). The file must have its
    moov box last (ffmpeg's default), so no chunk offsets change."""
    data = bytearray(open(mp4_path, "rb").read())
    pos, boxes = 0, []
    while pos < len(data):
        size, kind = struct.unpack_from(">I4s", data, pos)
        if size < 8:
            raise ValueError("bad box")
        boxes.append((pos, size, kind))
        pos += size
    pos_moov, size_moov, kind = boxes[-1]
    if kind != b"moov":
        raise ValueError("moov is not the last box")
    manifest = json.dumps({
        "version": 1,
        "mastering_dsp": {"compressor": {"enabled": False}, "limiter": {"enabled": False}},
        "stems": [{"name": NAMES[s], "color": COLORS[s]} for s in STEMS],
    }).encode("utf-8")
    stem_box = box(b"stem", manifest)
    # an existing udta must receive the stem box (Mixxx only reads the first udta)
    p, end, udta = pos_moov + 8, pos_moov + size_moov, None
    while p < end:
        size, kind = struct.unpack_from(">I4s", data, p)
        if kind == b"udta":
            udta = (p, size)
        p += size
    if udta:
        up, usize = udta
        if up + usize != end:
            raise ValueError("udta is not the last child of moov")
        data += stem_box
        struct.pack_into(">I", data, up, usize + len(stem_box))
        struct.pack_into(">I", data, pos_moov, size_moov + len(stem_box))
    else:
        add = box(b"udta", stem_box)
        data += add
        struct.pack_into(">I", data, pos_moov, size_moov + len(add))
    open(mp4_path, "wb").write(bytes(data))


def vocal_bars(vocals, sr, settings, track_id):
    """Vocal energy per bar (0..1) on the same bar grid as the track's .sdjf file."""
    sdjf = os.path.join(settings, "smartdj", "features", "track_%d.sdjf" % track_id)
    if not os.path.exists(sdjf):
        return None
    s = mn.read_sdjf(sdjf)
    mono = vocals.mean(0)
    values = []
    for b in range(s["bars"]):
        a = int((s["first"] + b * s["bar_seconds"]) * sr)
        z = int((s["first"] + (b + 1) * s["bar_seconds"]) * sr)
        seg = mono[max(0, a):max(0, z)]
        values.append(float(np.sqrt(np.mean(seg ** 2))) if len(seg) else 0.0)
    v = np.array(values)
    v = v / (np.percentile(v, 95) + 1e-9)
    return np.clip(v, 0.0, 1.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ffmpeg", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--settings", required=True)
    ap.add_argument("--song", action="append", required=True, help="trackId=path")
    a = ap.parse_args()
    from demucs.pretrained import get_model
    model = get_model("htdemucs")
    model.eval()
    os.makedirs(a.out, exist_ok=True)
    os.makedirs(os.path.join(a.settings, "smartdj", "vocals"), exist_ok=True)
    for item in a.song:
        tid, path = item.split("=", 1)
        tid = int(tid)
        base = os.path.splitext(os.path.basename(path))[0]
        out_file = os.path.join(a.out, base + ".stem.mp4")
        vfile = os.path.join(a.settings, "smartdj", "vocals", "track_%d.sdjv" % tid)
        if os.path.exists(out_file) and os.path.exists(vfile):
            print("skip", base, flush=True)
            continue
        print("separating", base, flush=True)
        try:
            stems, sr = separate(path, model)
            with tempfile.TemporaryDirectory() as tmp:
                inputs = ["-i", path]
                for s in STEMS:
                    p = os.path.join(tmp, s + ".wav")
                    sf.write(p, stems[s].T, sr, subtype="PCM_16")
                    inputs += ["-i", p]
                cmd = [a.ffmpeg, "-y", "-loglevel", "error"] + inputs + ["-map", "0:a"] + \
                      sum([["-map", "%d:a" % (i + 1)] for i in range(4)], []) + \
                      ["-c:a", "aac", "-b:a", "192k", "-ar", str(sr), "-ac", "2", "-map_metadata", "-1",
                       "-fflags", "+bitexact", "-flags:a", "+bitexact", out_file]
                subprocess.run(cmd, check=True)
            add_stem_manifest(out_file)
            v = vocal_bars(stems["vocals"], sr, a.settings, tid)
            if v is not None:
                open(vfile, "w").write("SDJV1 %d %s\n" % (len(v), " ".join("%.4f" % x for x in v)))
            print("done", base, flush=True)
        except Exception as e:  # keep going with the next song
            print("FAILED", base, repr(e), flush=True)
            if os.path.exists(out_file):
                os.remove(out_file)


if __name__ == "__main__":
    main()
