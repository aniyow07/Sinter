# Sinter design

How Sinter works and why it is built this way. Parts marked *planned* are not built.

## Overview

Sinter is a native desktop app that turns your own music library into something you can jam with: import any song, split it into parts on the local GPU, and mix parts from different songs live, locked to one tempo and one key.

Mixing stems from different songs in sync is known from games such as FUSER. Those work with a fixed set of songs; Sinter works with any song.

- **Core idea:** the library is a space you jam in, not a list you scroll.
- **Top priority:** performance — fast local separation, no audio dropouts, small CPU and RAM footprint, no Electron or WebView.
- **Stack decision:** native C++ (details below).

All model work happens once, at import, and is cached, so exploring and jamming never wait on the GPU.

## Features

1. **Import any song.** MP3, WAV or FLAC, split locally into vocals, drums, bass and other. An opt-in 6-stem split also separates guitar and piano, per song.
2. **Analysis.** Tempo, every beat, Beat 1 (downbeat), key and tuning, and song structure (verse, chorus, drop). Key is detected per section because songs change key.
3. **Library map.** Songs are placed by how well they fit together (tempo, key, energy). Grabbing a stem highlights what will sound good with it.
4. **Flexible slots.** Slots follow musical roles — groove, low end, lead, texture — instead of a fixed count. The app suggests a slot for each stem; the user can reassign it.
5. **Mix by section.** Pick "drums from song A's chorus", not just a whole song. The mix moves between sections like a real song, not one repeating loop.
6. **Smart suggestions.** The app proposes the next best pick using key, tempo, energy and frequency clash. A stem whose frequency range is already crowded ranks lower.
7. **Locking.** Every part is stretched to one tempo and shifted to one key. Vocals keep their natural tone. Swaps land on the next bar; section changes land on the next phrase (4 or 8 bars, the user picks), with the same 10 ms crossfade ending on the line. A slot can play one section of its song over and over (looped with a second renderer on the same audio, crossfaded on its last bar line). A scene can come in after the vocal: on the first bar line where the playing vocal is quiet on both sides, else at its loop end; otherwise on the next bar.
8. **Clean sound.** Each part is loudness-matched at import, with low-cut and EQ safeguards and a true-peak limiter on the final output.
9. **Beat lights and meters.** The beat being heard and the level of each part, on screen without ever stalling the audio.
10. **Manual fixes.** Buttons to set Beat 1, shift by one beat, and switch half or double tempo, because detection will sometimes be wrong. Also a different key, and sections edited by hand (move a boundary by a bar, relabel, split, merge). Fixes are stored apart from what was detected, so a re-analysis keeps them.
11. **Hold-to-play effects.** 21 effects, such as stutter, filter sweeps and tape stop, run while a key is held and snap back in time on release. Picks made during the hold drop in together on release, at the next bar.
12. **Record and export.** Record a jam, or export the current mix as a WAV or FLAC (a chosen number of bars, optional fade-out).
13. **Fast first play** (*planned*). The first \~30 seconds of a new song are separated first, so it can be played before the full split finishes.
14. **Shuffle.** One key picks other parts that go together from the whole library, at random but the better they fit the likelier, and brings them in together on one bar line. Locked columns stay as they are. A song it brings along leaves the pads again at a later shuffle, unless something still uses it or the user picked it by hand.

## Tech stack

Everything that ships is C++. Raw speed between Rust and C++ is a tie here; C++ wins because every core library is native C++ (no bindings) and JUCE's audio device layer is the most proven option on real consumer machines.

| Layer | Choice | Notes |
| --- | --- | --- |
| Language and build | C++20, CMake | MSVC (VS Build Tools 2026), x64 only, Ninja |
| Audio I/O, decoding, DSP | JUCE 9 audio modules only | No JUCE GUI. Shared-mode WASAPI by default |
| Window, input, GPU | SDL3 + SDL GPU API | One API over Vulkan, Metal and D3D12 |
| Controls | Dear ImGui | SDL GPU backend |
| Inference | ONNX Runtime 1.32 C++ API (GPU build, CUDA 13) | CUDA (TF32 off, memory pattern off), CPU fallback. Others (TensorRT RTX, Windows ML, CoreML) are *planned* |
| Separation model | Mel-Band RoFormer (Kim, MIT) for vocals, then htdemucs\_ft on its instrumental for drums, bass, other; htdemucs\_6s opt-in | STFT and inverse STFT in host code. See Analysis pipeline step 2 |
| Beats and downbeats | Beat This! final0 (MIT code and weights, exported to ONNX, GPU) + our bar decoder | Run on the mix; log-mel in host code; beats from a bar-pointer Viterbi decoder instead of peak picking |
| Key and tuning | drone v2 (MIT code and weights, ONNX, 0.44 MB, CPU) on the mix | Constant-Q transform and tuning in host code; one key per song for now |
| Structure | SongFormer with its MuQ and MusicFM encoders (ONNX, GPU) | Verse, chorus, drop boundaries. Non-commercial weights, see Model licences |
| Time-stretch and pitch | Signalsmith Stretch (MIT) | Formant compensation on vocals |
| Drums | Onset slicer (*planned*) | Hits re-placed on the grid instead of stretched |
| Concurrency | Lock-free single-producer/single-consumer queues | Debug-build allocation guard on the audio callback |
| C++ tests | doctest | One `sinter_tests` executable; optional tests read real files from env vars |
| Tooling | Python | Model export, parity tests, accuracy tests. Nothing in Python ships |

JUCE is dual-licensed under the AGPLv3 and a commercial licence. Sinter uses it under the AGPLv3, which is also Sinter's own licence.

## Architecture

Four threads, each with one job; only the audio callback has a hard deadline.

Import workers write analyzed stems to the cache. The render-ahead worker loads them, does all stretching and scheduled swaps ahead of time, and fills one lock-free buffer per part. The callback mixes those buffers with live controls. The UI sends bar-quantized commands and draws from the clock and peaks the callback publishes, never waiting on it.

## Analysis pipeline

Each song is analyzed once at import and cached by file hash, so the jam itself never waits on AI.

1. **Decode** the file to float audio.
2. **Separate** into 4 stems (6 when the user opts in for that song). htdemucs alone leaves hiss and vocal bleed, so two models run one after the other:
   1. Mel-Band RoFormer (Kimberley Jensen's vocal model, MIT) splits vocals from the instrumental. Its mel bands overlap; the band gather and the averaging of overlapping masks are inside the ONNX network, so the host code is the same for any RoFormer.
   2. htdemucs\_ft (4 networks, one per stem) splits the instrumental into drums, bass and other.
   3. The voice htdemucs\_ft still finds in the instrumental is added back to vocals, so bass and drums carry no ghost vocals.

   4. Opt-in, per song ("split in 6"): htdemucs\_6s (one network, 6 sources) runs on the song minus its vocals stem (or drums + bass + other if the original file is gone). Only its other, guitar and piano estimates are used, as soft masks (a Wiener filter: each STFT bin of the 4-stem "other" goes to the three in proportion to their power), so guitar and piano can only hold what "other" held, and the six stems still add up to the four. Vocals, drums and bass stay htdemucs\_ft's (better than 6s's own). Chosen over replacing "other" with 6s's other (6s's drums and bass differ from ft's by -14 to -21 dB, so parts would be counted twice or lost: -19 dB sum error on a test song) and over subtracting guitar and piano from "other" (6s can put sub-bass into guitar/piano, which would leave an inverted copy in "other"). Parity: ONNX vs PyTorch on the CPU -66 to -97 dB per stem over 30 s; ONNX on the GPU vs PyTorch on the CPU -116 dB on one chunk (C++ test). About 80 s for a 234 s song on the RTX 5050 (9.5 s in the network; the rest is host-code STFTs), about 3.3 GB of GPU memory.

   Runs in C++ (`src/separation/`) through ONNX Runtime on the GPU; its stems match the Python ONNX pipeline within -98 to -109 dB. Cost: about 1.6 GB of models and about 3 min per song on the RTX 5050 (a 177 s song: 180 s, of which 77 s in the RoFormer network and 25 s in htdemucs\_ft; the rest is host code). FP16 RoFormer and faster host STFTs are the next speed-ups if needed.
3. **Beats and Beat 1** with Beat This!, run on the mix. Store a time for every beat (a tempo map), not one BPM, so tempo drift in live recordings is handled. Runs in C++ (`src/analysis/`), about 1-2 s per song. The network's beat and Beat 1 probabilities go through a bar decoder (`beat_decoder`, reference `tools/export/beat_decoder.py`, same output in C++ and Python) instead of picking peaks one by one:
   - Viterbi over a bar pointer (as madmom's DBN downbeat tracker): the tempo drifts slowly but cannot jump (double-time hi-hats are not followed), every bar has the same number of beats so Beat 1 cannot hop; decoded with 3 and with 4 beats per bar, the better fit wins. 55-215 BPM.
   - Beats before the first and after the last clear beat are dropped; a beatless stretch inside the song (2+ bars) gets evenly spaced beats at the song's tempo; a single short bar keeps its beats.
   - Each beat lands on the probability peak between frames (sub-frame timing).
   - Settings are the published defaults, not tuned per song. The drums stem was tried (larger of mix and drums per frame): no better on 4 songs, worse on one (it followed double-time hi-hats), so it is not used.
   - GTZAN (998 30-s clips, 10 genres, `tools/accuracy/gtzan_beats.py`): beat F 0.879 vs 0.887 for peak picking, Beat 1 F 0.777 vs 0.782, longest correct run 0.765 vs 0.748 of each clip. Short clips are as accurate as before; the gain is no slips over whole songs (on one song, 21 odd beat gaps down to 2). Tempo penalty 20-100 changes scores by under 0.01, so madmom's default (100) stays.
   - The library flags a song "check" when more than 5% of its bars have an unusual beat count or more than 5% of its beat gaps are 15% off (free tempo, rubato, live); manual fixes still apply.
     On GTZAN it flags 8% of clips (36% of classical); flagged clips score beat F 0.60 vs 0.95 for the rest.
4. **Tuning** measured once per song as a cents offset from A440 (librosa.estimate_tuning's method: interpolated STFT peaks, the most common offset from the semitone).
5. **Structure**: verse, chorus and drop boundaries, snapped to bar lines.
6. **Key** with drone on the mix: one of 24 keys plus its probability, from a constant-Q transform tuned to the song's tuning (drone itself tunes to the nearest quarter tone, which got a song +48 cents sharp wrong). One key for the song, plus one per section (drone on the section's audio; silence and sections under 4 s get none; found with the sections, so a new key model finds the sections again too). Skip key correction when confidence is low (drum-heavy or atonal tracks).
7. **Loudness** per stem (EBU R128 / BS.1770) for gain matching.
8. **Feature vectors** per stem and per section (key, tempo, energy, frequency balance). These drive both the library map and the suggestions.
9. **Cache** stems compressed on disk (FLAC or 16-bit) plus all analysis results.

ORT settings: turn off thread spinning (`session.intra_op.allow_spinning=0`), cap intra-op threads, and run inference at low priority so it never steals cores from the audio threads. Every exported model gets a parity test against PyTorch, including the spectrogram front end. The parity reference runs on the CPU: GPU rounding alone moves htdemucs stems by -23 to -45 dB, so GPU results are compared against the CPU reference with a looser tolerance.

## Storage

Audio lives as FLAC files on disk; everything else lives in one SQLite database. Audio never goes in the database.

```
cache/
  library.db              SQLite
  stems/
    <content-hash>/
      vocals.flac
      drums.flac
      bass.flac
      other.flac
      guitar.flac, piano.flac, other_6s.flac   (6-stem only; other.flac is kept)
```

- Folders are keyed by a hash of the audio content, so moved or renamed files are still recognised and duplicates are stored once.
- The user's original file is never copied; only its path and hash are stored.
- Stems are 16-bit FLAC: lossless, so stretching doesn't amplify artifacts, and fast to decode. Roughly 80–100 MB per 4-stem song.
- Decoded float audio exists only in RAM, only for parts playing or queued.

| Table | Holds |
| --- | --- |
| songs | hash, original path, title/artist tags, duration, loudness |
| stems | song, stem type, file path, loudness gain, model version; a song split in 6 has six rows (its "other" row points at other\_6s.flac, with the 6-stem model version) |
| sections | song, start/end (seconds, as found), label (verse, chorus, drop), key, key confidence; put on the bar grid when read, so a Beat 1 fix moves them with the bars. Which model found them: `section_sets` |
| beats | song, beat times + Beat 1 indices as one binary blob per song |
| keys | song, key, confidence, 24 probabilities, tuning in cents |
| stem_features | stem, its energy in 8 frequency bands every 0.5 s as one blob, and the feature version; any section's feature vector is summed from these when needed, so section fixes never make them stale (for map and suggestions) |
| stem_roles | stem, its suggested role (groove, low end, lead, texture) and the version of the rule that suggested it; removed with the stem |
| user_overrides | manual Beat 1 shifts, ×2/÷2 fixes, key; role reassignments in `user_roles` (song, stem type, role; by type, so they outlive a new split); hand-edited sections in `user_sections` (the whole list: start in seconds at a Beat 1, label), which replaces the detected list until reset |
| model\_versions | which model produced each result, to know what to re-process |

User overrides live in their own table so re-analysis never wipes the user's corrections. Similarity search is brute force over in-memory vectors; no vector database.

**Role suggestions.** Each stem gets a role from its type: drums are groove, bass is low end, vocals lead, and the melodic stems (other, guitar, piano) are texture. The one exception is a song whose vocals are present in under 15% of its audible frames (a frame has vocals when the vocal stem is within 20 dB of the whole mix): there the melodic stem with the most energy in 400 Hz–6 kHz leads, if at least half of its own energy is there. Only the stored stem features are used, nothing is tuned to particular songs, and the user's reassignment always wins.

**Deleting a song.** A song can be deleted from the library after a confirmation: its stems, analysis and manual fixes are removed (no undo); the original file is never touched. Deleting runs on the import worker, after what is queued before it. The stem folder is renamed first, then the database row is deleted, then the folder: a file in use stops it with nothing lost, and leftovers are removed at the next start. Mixer slots that use the song become empty.

**Cache size control** (*planned*)

- A user-set cache limit, evicting least recently played songs first; an evicted song is re-split when next used.
- Optional compact mode: high-bitrate Opus, about a quarter of the size.
- Optional: skip storing "other" and compute it as mix minus the other three stems (needs the original file and sample-exact alignment).

## Role of Python

Python is a development tool only; nothing in Python ships.

1. **Model export** of Mel-Band RoFormer, htdemucs\_ft, Beat This! and the structure model from PyTorch to ONNX, once per model version (drone ships its own ONNX file, checked against its PyTorch weights).
2. **Parity tests** comparing PyTorch and ONNX outputs, including the spectrogram front end reimplemented in C++.
3. **An accuracy test** (`tools/accuracy`) of beats, tempo, key and sections on your own songs, against a hand-written answer key.
4. **Experiments** (model comparisons, key settings, suggestion scoring), with the winner ported to C++.

## Audio engine rules

The rule that drives the engine: heavy work happens ahead of time, and the audio callback stays tiny.

**Render-ahead worker (50–100 ms ahead)**

- Time-stretching, pitch-shifting and warping to the tempo map.
- Bar-quantized swaps and phrase-quantized section changes. Every event is known in advance because it is quantized.
- One output buffer per part, not a premixed buffer, so the callback can still control each part.
- Key shift and tuning are combined into one fractional transpose per part (e.g. −2 semitones + 0.31 for tuning) and passed to Signalsmith once.
- Resampling (44.1 kHz stems to a 48 kHz device) happens here, never in the callback.
- Runs at real-time priority: MMCSS "Pro Audio" on Windows.

**Audio callback (hard deadline)**

- Mix, live faders, mutes, solos, EQ and filter sweeps, so controls feel instant.
- Every gain, mute or solo change is ramped over 5–10 ms to avoid clicks.
- Low-cut guardrail and a look-ahead true-peak limiter on the master bus.
- Hold-to-play effects on the master bus, any of them together. They start at once on the press, with 10 ms fades; the parts and the beat grid keep running underneath, so a release lands back in time.
- Publishes the playback position + timestamp and audio peaks for the UI.
- No allocation, locks, system calls, file reads or page faults. Enforced by a debug-build allocation guard (see Project setup).

**Export**

- A private mixer (the same code as live playback, with no sound device and no render worker) runs on a low-priority background thread, faster than real time, so an export never touches what is playing.
- The file starts on Beat 1 of the master grid, is exactly the chosen number of bars long, and has no count-in or metronome. It ends with a 10 ms fade, or a fade-out over the last bars.
- Written as a `.part` file and renamed when complete: a cancelled or failed export leaves nothing behind.

**Beat lights and meters**

- The mixer publishes its clock (beat position and timestamp) and one level per slot through atomics. The UI works out the beat being heard: minus limiter, device and user-calibrated latency. The UI never waits on the audio thread.

**Stretch limits**

- Use half or double time when it shrinks the stretch (a 65 BPM song plays as 130).
- Within ±20% stretching sounds clean. Nothing is blocked: parts are shown white (within 20%), orange (20–40%, usually fine for drums and bass, vocals sound processed) or red (beyond 40%), with the exact stretch on hover.
- Pitch shifts: pick the smaller direction (never beyond 6 semitones); vocals degrade past about 3–4 semitones, so prefer shifting instrumental parts.

**Memory**

- One 4-minute stereo stem in float32 is about 85 MB; a full song about 340 MB.
- Keep only playing and queued parts decoded in RAM, loaded before playback. Everything else stays compressed on disk.

**Audio device**

- Shared mode at about 10 ms by default; exclusive mode and ASIO are not offered.
- Report true output latency to the beat lights, with a user calibration slider for Bluetooth headphones.

## Known risks and mitigations

The biggest risk is downbeat accuracy, not the language or the engine.

| Risk | Why it hurts | Mitigation |
| --- | --- | --- |
| Wrong Beat 1 or half/double tempo | Every swap and section change lands off the beat | ML tracker (Beat This!) + manual Beat 1, shift and ×2/÷2 buttons |
| Key detection errors (fifths, modulation) | Parts clash even when "in key" | Per-section key on harmonic stems; skip correction on low confidence |
| Large stretch ratios | Smeared drums, warbly vocals | Half/double time, and a warning colour beyond ±20% |
| Stem bleed (ghost vocals in "other") | Song A's vocal leaks under song B's | RoFormer vocals + htdemucs\_ft instrumental + leftover voice merged into vocals |
| HTDemucs ONNX export | Complex STFT ops don't export | STFT/iSTFT in host code; parity tests vs PyTorch (done for htdemucs: -79 to -88 dB per stem) |
| Slow, large separation | ~3 min and ~1.6 GB of models per import | Runs once per song, in the background; FP16 and faster STFTs are possible next steps |
| GPU provider gaps | TensorRT RTX needs RTX 30+; DirectML is in maintenance | CUDA, then CPU |
| Large GPU runtime | The CUDA path needs ~1.3 GB of DLLs beside `sinter.exe` (cuDNN 9, cuBLAS/cuBLASLt 13; cuBLASLt alone 490 MB) | Falls back to the CPU without them |
| GPU contention during separation | UI frame drops | Smaller chunks, low-priority inference |
| ORT threads spinning | Audio threads starved | Spinning off, capped thread count |
| Summed mastered stems too loud | Limiter pumping | Per-stem loudness matching at import |
| Bluetooth latency misreported | Beat lights out of sync | Calibration slider |

## Model licences

No model weights are in the repository; `tools/export` makes them from each project's own release.

- Mel-Band RoFormer (Kimberley Jensen's checkpoint, huggingface.co/KimberleyJSN/melbandroformer), Beat This! and drone are MIT. Many other RoFormer checkpoints state no licence: check before using one.
- Demucs code is MIT, but its author says the licence of the weights is not clear, and probably non-commercial for htdemucs\_6s. Do not redistribute them, converted or not, without settling that.
- SongFormer is CC BY 4.0 and its MusicFM encoder is MIT, but its MuQ encoder's weights are CC BY-NC 4.0: **non-commercial use only**. The app credits all three. Any commercial use would need another section model.

## Project setup

**Repo layout**

```
CMakeLists.txt
CMakePresets.json
cmake/        Dependencies.cmake (FetchContent, sinter_juce), OnnxRuntime.cmake (ORT + CUDA DLLs), SinterTarget.cmake,
              Package.cmake (the files the setup wizard installs)
src/          each folder is its own small library (sinter_<name>) with a README
  app/        main, SDL3 window, main loop
  audio/      device (JUCE), callback, render-ahead worker, mixer, limiter
  dsp/        stretch wrapper, effects, EQ, limiter, ramps
  separation/ ONNX sessions, STFT, RoFormer and htdemucs host code, stem splitter
  analysis/   beats, key, tuning, sections, loudness, features
  convert/    original Demucs files -> ONNX without Python, for the setup wizard
  tools/      command-line developer tools (sinter_split)
  library/    SQLite, stem cache, import queue
  project/    saved projects
  session/    the mix being made and the open project, without UI
  ui/         the pages of the app, ImGui panels, map
  common/     lock-free queues, audio clock, logging
tools/        Python: model export, parity tests, accuracy test; build.ps1 (dev shell + build, logged),
              build_installer.ps1
models/       exported .onnx files (not committed; made by tools/export)
installer/    the Windows setup wizard (Inno Setup)
tests/        C++ unit tests + golden-output tests
```

Third-party code (JUCE, SDL3, ImGui, doctest, Signalsmith Stretch, SQLite) comes in through CMake FetchContent at pinned tags, so there is no `third_party/` folder. JUCE modules are compiled once, in the `sinter_juce` static library, and linked privately by the modules that use them. ONNX Runtime 1.32 (Microsoft's NuGet package) and cuDNN 9 for CUDA 13 (NVIDIA's wheel) are pinned, hash-checked downloads; cuBLAS comes from the installed CUDA 13 Toolkit. Their DLLs are copied next to the programs. Executables build to `build/<preset>/bin/`.

**Setup wizard**

`tools/build_installer.ps1` builds the release app, collects what it needs with `cmake --install --component app` (`cmake/Package.cmake`) and packs that with Inno Setup (`installer/`). An installed Sinter reads `models\` and `fonts\` beside `sinter.exe`; a development build has none there and reads the source tree (`common/app_files.h`).

- Inside the setup: the app, the Demucs converter and its recipes, ONNX Runtime, the Visual C++ runtime, fonts, the models' settings files and all licences.
- Downloaded after the app is installed, each file checked against its SHA-256: the models that Sinter converted itself, Demucs' original files (converted on the PC, because the licence of its weights is not clear) and drone from its maker. A finished file is moved into place at once, so running the setup again after a stop gets only the rest.
- NVIDIA's cuDNN and cuBLAS are never in the setup: their terms do not allow an open-source licence to cover them. The wizard copies them from an NVIDIA install on the PC, if it is not older than the versions Sinter is tested with, or downloads them from NVIDIA once its terms are accepted.
- The NVIDIA card has to be Turing or newer with driver 580 or newer (CUDA 13); otherwise the wizard says so. Without NVIDIA's files Sinter uses the processor.
- `installer/model_card.md` is the page for the place where the converted models are hosted: who made each one, its licence and what was changed.
- Uninstalling removes only what was installed or downloaded, by name; the library, projects and recordings stay.

**Engine rules (non-negotiable)**

- Nothing in the audio callback allocates, locks, logs, reads files or calls the OS. A debug-build allocation guard enforces this.
- Threads talk only through lock-free single-producer/single-consumer queues and atomics.
- Every musical event is scheduled by sample position ("at bar N"), never by wall-clock time.
- Every gain or mute change is ramped over 5–10 ms.
- Every exported model has a parity test before it is used in C++.
- Target platform: Windows with an NVIDIA RTX GPU.

**Allocation guard (replaces RealtimeSanitizer on Windows)**

RealtimeSanitizer needs Clang on Linux or macOS, so on Windows/MSVC Sinter has its own check, in debug builds only:

1. A thread-local flag is set when the audio callback starts and cleared when it ends (an RAII scope object).
2. Global `operator new` / `operator delete` are replaced in debug builds; if the flag is set, they break into the debugger and log the call stack.
3. Release builds compile the guard out entirely: zero cost for users.

## Out of scope

- **Multiplayer and share links.** Syncing a mix only works if everyone has the same song files, and with user-provided music they won't. Streaming separated stems of copyrighted songs to others is also legally risky.
- **Exclusive-mode audio and ASIO as defaults.** Swaps wait for the next bar anyway, so extra-low latency adds nothing to the core action, and exclusive mode silences other apps.
- **A WebView or Electron UI.** It adds Chromium's multi-process overhead and puts the audio clock behind a process boundary from what is on screen.
