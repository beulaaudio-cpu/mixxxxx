# SmartDJ: AI Automated DJ Software (a fork of Mixxx)

## Project details (put these in the About dialog, README and file headers)
- Software name (working title): DJSharky - AI Automated DJ Software
- Developer / owner: Sanjay C  
- Built on: Mixxx, https://github.com/mixxxdj/mixxx (licence GPL v2 or later)
- Platforms: Windows and Linux
- Target user: a beginner Tamil DJ in Tamil Nadu. Clients mostly ask for kuthu and Tamil beat songs; also gaana, folk, melody, retro, remix.

## Rules for Claude Code
1. Work only in a private fork. Do NOT open pull requests or issues on the upstream Mixxx repo. Read Mixxx's `AGENTS.md` first and follow it.
2. Every new file starts with a header: project name, developer `[YOUR NAME]`, "AI-assisted code (Claude)", GPL-2.0-or-later.
3. Keep Mixxx's licence and copyright notices. The fork must stay GPL. Show "Based on Mixxx" in the About dialog and do not present it as the official Mixxx.
4. Commit after each step.the folder you're working is mixxx's open source folder taken from github
5. Before changing anything, build stock Mixxx (`tools/*_buildenv.sh`, Mixxx CONTRIBUTING.md build instructions) and confirm it runs.
6. Keep decision logic free of Qt so it can be unit tested alone. Keep changes to existing Mixxx files small and gated by a "SmartDJ enabled" setting.
6a. Edit code directly with the editor tools. Do not write or run Python (.py) scripts to generate or modify source files.
7. Never do heavy work on the audio thread. Never overwrite cues the user set.

## What the DJ wants
Press play and 2-3 buttons. The software then picks the next song, beatmatches it with pitch, sets cues, and blends. The DJ only reads the room and tells the software.

DJ controls:
- **Mix length**: Quick (blend finishes within ~60 s), Medium (within ~120 s), Full (automatic natural position, usually the outro).
- **Trigger on the outgoing song**: Auto, when the last minute starts, or at the half of the song.
- **Entry on the incoming song**: its start (intro), its middle, or cued so the first drop lands as the blend ends.
- **Floor mood**: warm-up, build, peak, cool-down, plus energy up/down.
- **Genre buttons**: Kuthu, Tamil Beat, Gaana, Folk, Melody, Retro, Remix.
- **Search box**: type a song name, load the best match to the free deck with cues ready, matched to what is playing.
- **Suggestions list**: top 5 next songs with a short reason (pitch %, key, energy, genre). One tap accepts.

Honest limits (state them in the README):
- The software cannot see the dance floor. The mood and genre buttons are how the DJ tells it.
- Genre comes from the library's genre tags at first. Real audio genre/mood detection is an optional later phase.
- No downloading songs from YouTube etc. "Online search" must use youtube music or spotify or any music streamers

DJ Agent:
- There must be a agent for user which it connects the software and AI.
- Use any open source AI LLM for djing from ollama,huggingface , anywhere and let the llm run locally.
- The minimum spec for running the LLM is i3 - 8th gen , UHD Graphics 128mb . Think enough to understand the vibe and understand the two deck song waveforms and more and more.

## What Mixxx already has (verified in source)
- `src/library/autodj/autodjprocessor.{h,cpp}`: queue, fade begin/end per deck (`DeckAttributes::fadeBeginPos`, `fadeEndPos`, `startPos`, normalised 0..1), intro/outro marker controls, `fadeNow()`, transition modes. Times are playback seconds (already divided by deck rate).
- It does NOT turn on sync, so stock Auto DJ does not beatmatch. Fixing this is the biggest gap.
- `calculateTransition()` recomputes fade points on seek or rate change and requires state `ADJ_IDLE`. A SmartDJ plan needs a lock flag so it is not overwritten.
- The fade starts in `playerPositionChanged()` just before `otherDeck->play()`. Fade completion returns the state to `ADJ_IDLE`.
- Analyzers: `src/analyzer/analyzer.h` (`initialize / processSamples / storeResults / cleanup`), registered in `src/analyzer/analyzerthread.cpp` (Beats, Key, Silence). A new analyzer must run after Beats so the beat grid exists.
- Cues: `Track::createAndAddCue(type, hotCueIndex, FramePos start, FramePos end, RgbColor)`, `findCueByType`, `findHotcueByIndex`, `Cue::setLabel/setColor/setEndPosition`. See `AnalyzerSilence::setupMainAndIntroCue/setupOutroCue` for the pattern. Beats: `getBeats()->firstBeat()`, `getBpm()`.
- Deck controls (ControlObjects) such as `[ChannelN],sync_enabled`, `rate`, `rate_ratio`, `playposition`, `hotcue_X_activate`. Verify exact names in the source.
- Mixxx has no streaming-service integration.

## Build order (commit after each step, test before moving on)

### Step 1. Setup
Clone, branch `smartdj`, build stock Mixxx on Windows and Linux, run it. Add the project details above to README and About. Add a CMake target for the SmartDJ code plus a unit-test target (Mixxx uses GoogleTest in `src/test/`).

### Step 2. Core decision logic (Qt-free, unit tested)
Write small Qt-free modules:
- **Key compatibility**: parse Camelot ("8A"), Open Key ("1m"/"1d") and normal names ("Am", "F#m", "Bb"); score same key, +-1 (clean), relative major/minor (clean), +-2 (medium), others (poor); unknown key = neutral.
- **BPM matching**: smallest pitch change to match a target tempo, also trying half-time and double-time (87 vs 174). Default maximum pitch change +-6% (setting). Report pitch %, rate and octave.
- **Genre profile**: map tag text to a genre (kuthu/koothu, gaana, folk, melody, retro, remix/edm/club, rap, devotional, mass/beat/dance = Tamil Beat). Table of typical BPM window and energy per genre as editable defaults (tune on the DJ's real library). Fold double/half-time BPM errors into the genre window (e.g. 190 becomes 95 for kuthu).
- **Floor model**: mood sets a goal energy (warm-up ~0.35, build ~0.6, peak ~0.9, cool-down ~0.3), nudge +-0.15, live value eases toward the goal (~60 s time constant); genre filter set.
- **Recommender**: for each library track (not current, not recently played, genre allowed, tempo mixable) score = weighted BPM closeness (0.35), key (0.2), energy vs target (0.25), genre (0.2); return the best N with a reason string.
- **Mix planner**: input outgoing deck state (position, duration, effective BPM, first beat, outro start) + incoming track + request (length, trigger, entry). Output blend start, blend length, incoming start, incoming rate. Rules: bars are 4 beats; blend starts on a bar boundary at least ~4 s ahead (time to load and sync); Quick blend = 4 bars and must finish within 60 s; Medium = 8 bars within 120 s; Full = length from the overlap of the outgoing outro and incoming intro (floor to 4-bar steps, between 8 and 32 bars) starting at the outro; Last-minute and Half triggers snap to the nearest bar; never schedule in the past; never run past the song end; Drop entry = incoming drop minus blend length (in track seconds).
- **Cue generator**: collect loudness per hop from decoded audio, average per bar on the beat grid, normalise within the track (5th to 95th percentile), smooth, threshold at ~0.55, merge runs shorter than 2 bars. Derive: Start (first beat), Drop (first high run of at least 4 bars; if none, bar 16; if it starts loud, bar 8), Breakdown (next low run of 4+ bars), Drop 2 (high run after it), Middle (8-bar phrase near the song middle, skipped if another cue is within 4 bars), Mix out (start of trailing low run, else last 16 bars), End (last sound). Fixed pad order: 1 Start, 2 Drop, 3 Breakdown, 4 Drop 2, 5 Middle, 6 Mix out, 7 End, with colours. Also return intro end, outro start and a rough 0..1 energy estimate. Flat or too-short tracks must fail safe.
- **Search**: fuzzy title and artist matching; every query word must match (exact, prefix, or small typo); fold Tamil transliteration (aa/a, ee/i, oo/u, th/t, zh/l, w/v, double letters) so Vaathi = Vathi and Koothu = Kuthu.

Write unit tests for each, including a synthetic song with a known layout (intro, drop, breakdown, second drop, outro) to check cue positions within one bar.

### Step 3. Smart cues analyzer
`src/analyzer/analyzersmartcues.{h,cpp}`: feed the loudness collector in `processSamples`, in `storeResults` use the beat grid and the cue generator, create hot cues only in EMPTY slots (label and colour), set intro end and outro start on the existing Intro/Outro cues, store the energy. Register it after Beats and Silence in `analyzerthread.cpp`. Add a preference to enable it. Re-running must be safe (idempotent).

### Step 4. Library adapter
Build the list of track profiles (id, artist, title, genre, BPM, key, duration, play count or last played, cue positions, stored energy) from the library database. Check real table and column names in `src/library/dao/trackdao.*`. Define an `ITrackSource` interface; the first implementation is the local library.

### Step 5. Auto DJ patch (small and gated)
- Add `applySmartTransition(fromBeginSec, transitionSec, toStartSec)` that sets fade begin/end and start position for the current from-deck and sets a lock flag that `calculateTransition()` respects; clear the lock when the fade completes or the track changes.
- Before the incoming deck starts, enable `sync_enabled` on it (only when the pitch change is within the limit).
- After the fade completes, disable sync and ramp the deck rate back toward normal with a timer so the next song does not stay stuck at the old tempo.
- Behaviour with SmartDJ off must be exactly stock Mixxx.

## AI Mix Brain: the AI makes the mix, the software only carries it out

Decision (Step 2 and Step 5 built the safe machinery; this decides who drives it): mix points must come from an AI that looks at and listens to the audio of BOTH songs, not from a timeline rule such as "last minute" or "bar 16". The hand-written planner from Step 2 stays, but only as (a) a safety checker, (b) a fallback when the AI is missing or unsure, and (c) the baseline the AI must beat in tests.

### Who does what
- **AI (Mix Brain)** decides: mix-out point on the outgoing song, mix-in point on the incoming song, blend length, transition style (blend, quick cut, echo-out), and which vocal/instrumental parts may overlap. It also says how sure it is (confidence 0..1) and why, in one short line (shown in the panel in English or Tamil).
- **Software** only: snaps the AI's points to the beat grid, rejects anything unsafe (in the past, past the song end, over the pitch limit, would overwrite a DJ cue), then runs it through `applySmartTransition()` from Step 5. If confidence is low or a check fails it falls back to the rule planner and says so.
- **The DJ** still reads the room: mood, genre and energy buttons, and Accept / Shift / Reject on every AI mix. Those clicks are saved as training data.

### What "seeing and hearing the waveform" means here
- **Seeing:** the model gets a picture of each song's tail and head: a mel-spectrogram (and the waveform envelope) for the last and first 64 bars, with the beat and downbeat grid drawn in. This is the same idea as the published cue-point detector that treats a spectrogram as an image and uses an object-detection network to find cue points ([Argüello et al., ISMIR 2024](https://arxiv.org/abs/2407.06823)).
- **Hearing:** per-bar audio features and a small audio embedding: loudness, low/mid/high energy, onset density, vocal-activity (is someone singing), and harmonic key. Vocal-activity matters a lot for Tamil kuthu and gaana, where two sung hooks clashing sounds bad.
- **Runs offline once per song:** the heavy listening happens in the background when a song is analyzed (like the smart cues analyzer) and the result is cached. Mixing time only runs a very small model on the two cached summaries. This is how it stays inside the i3 8th gen / UHD 128 MB limit.

### Use an open model or train one? Recommendation: both, in this order
1. **Use existing open models first (no training).** Do not train from scratch: it needs thousands of labelled DJ mixes and a GPU. Candidates to try, all to be measured on your PC before choosing:
   - Song structure and beats: [All-In-One Music Structure Analyzer](https://github.com/mir-aidj/all-in-one) (tempo, beats, downbeats, intro/verse/chorus/bridge/outro sections) and [SongFormer](https://arxiv.org/html/2510.02797) (newer, open code and model).
   - Cue-point "seeing" model: the open checkpoint and dataset from the cue-point paper above (about 21k expert cue points on nearly 5k tracks). Check its licence before use.
   - Tamil text and speech, only where needed: [IndicConformer](https://aikosh.indiaai.gov.in/home/models/details/indic_conformer_model_for_asr.html) and Tamil Whisper fine-tunes such as [whisper-tamil-large-v2](https://huggingface.co/vasista22/whisper-tamil-large-v2). These were measured on read speech, not on sung film songs, and the large ones are too heavy for the i3, so they are an optional offline step, not part of mixing.
2. **Then train a small model on the DJ's own data (fine-tune, not from scratch).** Western datasets contain little kuthu, gaana or Tamil beat music, so the open models will be weaker on your library. Freeze the pretrained encoder and train a small head that predicts mix-out point, mix-in point, length and style. Training data: (a) your Mixxx hotcues and the Intro/Outro cues you fix by hand, (b) every Accept / Shift / Reject on an AI mix, (c) optionally recordings of your own sets, cut at the transitions. Training runs on a dev machine with Python and PyTorch, then the model is exported to ONNX.
3. **Run in the app with ONNX Runtime (C++), no Python on the DJ laptop.** The model files are versioned and loaded at start. If they are missing the app still works with the rule planner.

### Where Tamil comes in (honest scope)
- **Tamil in the audio:** vocal-activity and phrase boundaries (do not cut a sung line, do not stack two vocals). This does NOT need word-level Tamil speech recognition.
- **Tamil in the chat:** the DJ Agent (local LLM) understands Tamil, Tanglish and English requests ("next oru kuthu podu", "mood ethu peak ku") and turns them into the mood, genre, energy and search buttons. It never moves faders or decks itself. Which small local LLM is good enough in Tamil on an i3 is unknown: benchmark Qwen, Gemma, Llama and Phi small models on 20 real Tamil prompts before choosing.
- **Tamil in the data:** genre tags (kuthu, gaana, folk, melody, retro, remix) stay as in Step 2.

### Build order for the AI part (each phase ends with a test the DJ can hear)
- **A0. Spike on this PC (1 evening):** run the candidate models on 10 of your tracks. Record speed per song and whether the sections and mix points look right. Choose or reject each candidate. No app changes.
- **A1. Mix Brain interface:** a `MixProposal` struct (mix-out, mix-in, length, style, confidence, reason) and a `IMixBrain` interface, with the existing rule planner as the first implementation. Add the safety checker. Unit tests: any unsafe proposal is rejected, a low-confidence one falls back.
- **A2. Listener (offline analyzer):** per-bar features, vocal-activity and spectrogram summary saved per track, like the smart cues analyzer. Add a settings switch.
- **A3. Pretrained brain:** plug in the best open model from A0 behind `IMixBrain`. Compare against the rule planner on your tracks in a blind A/B.
- **A4. Feedback loop:** Accept / Shift / Reject buttons in the panel, logged with the features. Show "AI mix, 82% sure, because ..." in the panel.
- **A5. Train the head:** fine-tune on the logged data (aim for 100+ judged mixes), export to ONNX, repeat the blind A/B.
- **A6. DJ Agent:** Tamil/Tanglish local LLM as described above.

### Exit criteria, so we know the AI is better and not just fancier
- On your 20+ tracks the AI mix-out and mix-in points land within 1 bar of the points you would pick, at least as often as the rule planner. Blind A/B: you prefer or tie the AI mix in most pairs.
- 100% of AI proposals pass the safety checker or fall back cleanly. No crash, no stall, no silence gap, no cue overwritten.
- Listening runs in the background without audio dropouts on the minimum spec.

### Risks
- No guarantee the AI beats the rules until it is measured on your music, which is why A0 and the blind A/B come first.
- Dataset and model licences must be checked before bundling. Your own songs are copyrighted: use them only for local analysis and training on your machine, never in anything that is shared.
- Offline listening time per song on the i3 is unknown until A0.

### A0 results (measured on this PC, Ryzen 5 5600GT, torch limited to 4 CPU threads; your i3 will be slower)
Tested on the 6 tracks in `C:\Users\MainPC\Music`. Scripts, raw numbers and one picture per track are in `docs/ai-spike/`. There is NO ground truth yet (nobody has marked where the DJ would mix), so these numbers show speed and obvious sanity only, not accuracy.

| Candidate | Result | Verdict |
|---|---|---|
| **Beat This** (neural beats + downbeats, pip `beat_this`) | Installs and runs on CPU under Python 3.14. 8-13 s per 3-4 minute song (about 0.05x real time); model loads in 17 s. 4 beats per bar on all 6 songs. Beats are 20 ms frames, so its BPM is coarse (150 vs Mixxx 154 on one song) and 3 songs show uneven beat spacing that needs a look. | **Adopt for bar/downbeat positions** used to build features. Keep Mixxx's own grid for sync. |
| **All-In-One structure analyzer** (pip `allin1`) | Does not run: needs `madmom`, an old package that fails to build on Windows with Python 3.14 / NumPy 2. | **Reject for now.** Revisit only in a separate Python 3.10 environment. |
| **SongFormer** | Not run. Its paper reports 2-4 s per song on a data-centre GPU and it uses two large pretrained encoders (MuQ, MusicFM). | **Reject for the i3 target.** Too heavy. |
| **Cue-point object-detection model** (Argüello et al.) | Not run. The paper says code, checkpoint and 21k-cue dataset are public but its page gives no link, and the licence is not stated. | **Still open:** find the repository and its licence before deciding. |
| **Demucs vocal separation** (pip `demucs`, htdemucs) | Works on CPU: 190 s for a 216 s song (about 0.9x real time) on this PC. On an i3 expect several minutes per song. | **Offline "teacher" only.** Too slow to run on a whole library; use it on a few dozen songs to produce vocal labels for a tiny vocal-activity model. |
| **Classic baseline** (bar-level loudness and spectrum, self-similarity novelty, no neural net, built on Beat This bars) | 14-22 s per song. Finds the big loudness steps and the song ending sensibly (e.g. first drop at 32.7 s on Ooroda Oththa Don, 77.9 s on Bindaas) but misses some sections (a clear breakdown near 129 s in Bindaas was not marked). | **Use as the baseline the AI must beat**, and as the source of training features. |

What this changes in the plan:
1. The "hearing" front end is Beat This bars + our own per-bar features. No heavy structure model is needed for the first version.
2. Training data, not model choice, is now the real blocker. A1/A2 stay as planned, but **A0b is added: the DJ marks mix-out and mix-in points on the 6 tracks** (and then more) so there is something to measure against.
3. Vocal awareness will be a small model trained against Demucs output, not Demucs itself.

### Revision after A0: the AI marks the hot cues and the mix points, on a very low-end PC
The DJ's requirement: a local AI model that runs on a very low-end PC and decides the cues and the mix from the **waveform, the lyrics, the beats and the mood / dance stage the DJ enters**, not simple automation. This replaces the earlier idea of a pretrained heavy model plus a small head.

**MixNet-Tiny (the model).** One small neural network, about 20k-1M parameters, written as plain C++ inference with no extra library (no ONNX Runtime, no Python on the DJ laptop). The network file is a small binary (`.sdjm`) that the training tool writes and the app loads; the file format and the C++ forward pass are unit tested against hand-computed numbers.
- **Input, one row per bar of the song** (bars come from the beat grid): low/mid/high band energy, loudness, onset density, spectral movement, a singing-voice probability, how steady the beat is, whether a lyric line starts in this bar (if lyrics are known), plus the DJ's choices repeated on every row: mood (warm-up / build / peak / cool-down), energy up/down, genre, and the stage type the DJ enters (e.g. dance floor, wedding, procession).
- **Body:** a few dilated 1-D convolutions over the bars, so every bar sees the 8-32 bars around it (what comes before and after), the way a DJ listens.
- **Output, per bar:** probability of each cue type: intro end / drop, breakdown, second drop, mix-out point, mix-in point, safe-to-overlap-vocals. The software picks the strongest peaks and writes them as hotcues in empty pads (labelled, coloured, never over a DJ's cue). The same outputs choose the mix points for a transition, so cues and mixing come from one model.
- **Second head (later, A5):** scores a pair (outgoing bar, incoming bar) for the chosen mood: does this exit into that entry sound right, and with what blend length.

**What the AI listens to, and how, on low-end hardware**
- **Waveform / beats:** computed once per song in the background (the smart cues analyzer already does the loudness part), cached, about 0.05x real time or less. Beats and bars from Beat This (measured in A0) or the existing Mixxx grid.
- **Singing voice:** a tiny classifier trained on Demucs output (Demucs is only a teacher, run once on a few dozen songs on a strong PC), then it runs cheaply on every song.
- **Lyrics, honestly:** (1) use lyrics that already exist: `.lrc` files or the lyrics tag in the song file, which give line times for free; (2) otherwise an optional Tamil speech-to-text pass run once in the background on a stronger PC or when idle, used ONLY for line / phrase boundaries and hook positions, not for exact words, because the Tamil models I found were measured on read speech, not on sung film songs; (3) with no lyrics the lyric input is masked and the model still works. Lyrics decide things like: do not cut in the middle of a sung line, do not stack two sung hooks.
- **Mood / stage:** the DJ's buttons are inputs to the model, so the same two songs can get a quick cut at a peak and a long blend at cool-down.

**How it learns without the DJ marking everything first**
1. *Bootstrap (no DJ work):* weak labels from the rule cue generator (Step 2), the novelty baseline and the Demucs vocal labels, over the whole library. This only teaches the model to be roughly as good as those teachers. No claim beyond that.
2. *Learn from the DJ while playing (the real gain):* every Accept / Shift / Reject on an AI cue or mix is a labelled example. Retrain on the dev machine from the log when enough is collected (aim for 100+ judged examples), ship a new `.sdjm`.
3. *Optional:* public cue datasets, only after checking their licences.
The AI hot cues are therefore marked by the model from the start, but their quality is NOT measured until the DJ judges them. Until the model beats the rule generator on the DJ's judged examples, the rule generator stays the default and the model's cues are labelled "AI (beta)".

**Budget for "very low end":** model file under 4 MB, forward pass under 50 ms per song after features exist, no per-song cost during mixing except reading cached rows, no GPU.

### A0b. Ground truth (needed before A3)
Open the pictures in `docs/ai-spike/` and, for each of the 6 songs, write down where you would start the mix OUT and where you would want the mix IN to start (in seconds or by listening in Mixxx). 20+ songs is the target; Accept / Shift / Reject on AI suggestions adds more later.

### Step 6. SmartDJ controller
A QObject created in `CoreServices` after the library, player manager and Auto DJ. It reads live deck state, owns the floor model, runs the recommender, asks the Mix Brain (above) for the mix points, puts the chosen track at the top of the Auto DJ queue, and applies the plan through the safety checker and `applySmartTransition()`. It never invents mix points itself: with no AI available it uses the rule planner and tells the DJ. Expose `[SmartDJ]` ControlObjects (quick/medium/full mix, energy up/down, mood and genre buttons, trigger and entry options, enabled, accept suggestion) so MIDI controllers and skins can bind to them.

### Step 7. UI panel
A Qt widgets panel opened from the menu or library: large buttons for Quick / Medium / Full, mood buttons, genre buttons, top-5 suggestion list with reasons, search box that loads the chosen song to the free deck with cues set. Make it usable at a gig on a laptop (big touch targets, high contrast).

### Step 8. Testing on real music
Unit tests stay green. Manual test with 10-20 of the DJ's own tracks: BPM fold sanity, cue placement, Quick/Medium/Full timing, no repeats, sync engages and releases, no tempo drift after a blend. Tune genre BPM windows, scoring weights and cue thresholds on that library.

### Step 9. Online source (do anything to implement this)
Implement `ITrackSource` for music online service the DJ let the user(DJ) enter the api key of any music providers like spotify , soundcloud and many more

### Step 10. Package
Windows build and Linux package per Mixxx docs. Short README for the DJ: setup, the buttons, the honest limits, and "Based on Mixxx (GPL)".

## Done means
- Unit tests pass; builds and runs on Windows and Linux.
- With two decks and a queue, pressing Quick, Medium or Full gives a sensible next song, starts it beatmatched, blends on a bar boundary at the planned time, then holds its own tempo.
- New tracks get the seven cues without touching any cue the user made.
- About dialog and README show: DJSharky, developer Sanjay C, based on Mixxx (GPL).

