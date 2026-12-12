<!-- DJSharky - developer: Sanjay C - AI-assisted text (Claude). Based on Mixxx, GPL-2.0-or-later. -->
# MixNet-Tiny training tool

The model that marks hot cues and picks mix points. The app only ever reads the
finished `.sdjm` file (plain C++, no Python); this folder is for the dev machine.

## Workflow

1. **Collect features.** Load or analyze songs in DJSharky. For every analyzed
   song the analyzer writes `smartdj/features/track_<id>.sdjf` in the Mixxx
   settings folder (Windows: `%LOCALAPPDATA%\Mixxx\`). Each file holds one row
   of numbers per bar (loudness, bass/mid/treble, brightness, onset density,
   position in the song, singing and lyric inputs) and the bars the rule-based
   cue generator picked, which are the first (weak) labels.
2. **Train.** Needs Python 3, `numpy` and `torch`:

   ```powershell
   python tools\smartdj\train_mixnet.py --features "$env:LOCALAPPDATA\Mixxx\smartdj\features" --out mixnet.sdjm --loo
   ```

   `--loo` first trains on all songs but one and tests on the one left out, so
   you see how it does on songs it has NOT seen. The tool also checks that the
   exported file gives the same numbers as the trained network.
3. **Use it.** Copy `mixnet.sdjm` to `<settings folder>\smartdj\mixnet.sdjm` and
   set `[SmartDJ] ai_cues 1` in `mixxx.cfg`. New analyses then use the model's
   cues (labelled "AI Drop", "AI Mix out", ...). If the file is missing, damaged
   or the wrong shape, the rule-based cues are used instead. Cues already in a
   hotcue slot are never overwritten, so the model only fills empty pads.

## What to expect (honest)

- With the weak labels alone the model can at best imitate the rule generator.
  With only a handful of songs it just memorizes them (measured on 6 songs:
  100% match on the songs it trained on, mostly wrong on unseen songs).
- It becomes useful only with many songs and, above all, with the DJ's own
  corrections (Accept / Shift / Reject), which are not collected yet.
- The DJ's choices (mood, energy, genre, stage) are already inputs to the
  model, but the weak labels do not depend on them, so they have no effect until
  there are labels that do.

## Files that must stay in sync

`train_mixnet.py` and `src/library/autodj/smartdjfeatures.h` share the channel
layout. `src/test/smartdj-test-data/golden.sdjm` is produced by
`python tools\smartdj\train_mixnet.py --golden src\test\smartdj-test-data` and
checked by a C++ test, so a change to the file format breaks a test.

## Stems (make_stems.py)

`make_stems.py` splits songs into drums / bass / melody / vocals with Demucs
(`htdemucs`, run on the CPU, about real time per song) and writes a
`<song>.stem.mp4` that Mixxx plays natively (one volume and mute per stem,
`[ChannelN_StemK]`). It also writes `<settings>/smartdj/vocals/track_<id>.sdjv`:
the singing energy per bar, on the bar grid of the song's `.sdjf` file.

Put the output folder inside your music folder and name it `DJSharky_stems`.
The AI then loads the stem copy of a song automatically (same title), reads the
waveform data of the original, and can use the stem techniques "Stem bridge"
and "Acapella swap". Only songs that were separated get them; there is no
real-time separation (too heavy for a low-end PC).

    python make_stems.py --ffmpeg <ffmpeg.exe> --out <Music>/DJSharky_stems \
        --settings <Mixxx settings dir> --song <track_id>=<file> [--song ...]

Do not run it while compiling: ffmpeg can fail to start under heavy load.
