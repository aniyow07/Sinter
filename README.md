# Sinter

Sinter is a desktop app for making mashups from your own music. Import a song and Sinter splits it into vocals, drums, bass and other on your GPU. Then you play parts from different songs together, all locked to one tempo and one key.

![The Jam page: songs as rows, stems as columns](docs/images/jam.png)

[Watch it in action](https://www.youtube.com/watch?v=GYJm41g2cJM), or [play a small demo in the browser](https://aniyow07.github.io/Sinter/). To use the app, [install it](#install) on Windows.

## What it does

- **Splits any song into stems:** vocals, drums, bass and other, or guitar and piano too. Everything runs on your PC.
- **Keeps parts in time and in key.** Sinter finds each song's beats, key and sections, then stretches and shifts every part to fit. You can correct anything it gets wrong.
- **Swaps on the bar.** Press a pad and the new part comes in on the next bar line, without a click.
- **Mixes by section:** the drums from one song's chorus under another song's verse.
- **Finds what fits.** It suggests parts that match what is playing, and Shuffle picks a new combination for you.
- **Scenes:** save up to eight setups and switch the whole mix at once, or let them play in order.
- **21 effects** to hold or latch, such as stutter, tape stop, echo and filter sweeps.
- **Records and exports** to WAV or FLAC.

## Install

Download `SinterSetup.exe` from [Releases](https://github.com/aniyow07/Sinter/releases) and run it. It installs Sinter for you alone, without administrator rights, and downloads the models: up to about 4.5 GB.

- Windows, 64-bit. An NVIDIA RTX card with driver 580 or newer is strongly recommended: without one, splitting a single song can take about an hour.
- The setup is new and not signed, so Windows may warn about an unknown publisher: choose "More info", then "Run anyway".

The rest of this page is for building Sinter yourself.

## What you need to build it

- Windows, 64-bit, with an NVIDIA RTX GPU. It is developed on a card with 8 GB of memory. Without a usable GPU it falls back to the CPU, which is much slower.
- [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/) with the C++ workload, including CMake 4.0 or newer and Ninja
- [CUDA Toolkit 13](https://developer.nvidia.com/cuda-downloads)
- [uv](https://docs.astral.sh/uv/) and Git, to prepare the models
- About 5 GB of disk space for the models, plus several more for the build and the Python packages

## Build

```powershell
git clone https://github.com/aniyow07/Sinter.git
cd Sinter
powershell -File tools\build.ps1 -Preset release
```

The first build downloads the libraries it needs. The app is then at `build\release\bin\sinter.exe`. It reads its fonts and models from this folder, so keep the folder where it is.

## Get the models

The models are not in this repository. These steps download each one from its authors and convert it for Sinter. Run them once, from the `Sinter` folder.

**1. Python tools**

```powershell
uv sync --project tools
```

**2. Stems**

```powershell
uv run --project tools hf download KimberleyJSN/melbandroformer MelBandRoformer.ckpt --local-dir models
curl.exe -L -o models\MelBandRoformer.yaml https://raw.githubusercontent.com/KimberleyJensen/Mel-Band-Roformer-Vocal-Model/main/configs/config_vocals_mel_band_roformer.yaml
uv run --project tools tools/export/export_roformer.py
uv run --project tools tools/export/export_htdemucs.py --model htdemucs_ft
uv run --project tools tools/export/export_htdemucs.py --model htdemucs_6s
```

**3. Beats and key**

```powershell
uv run --project tools tools/export/export_beat_this.py
git clone https://github.com/lvndry/drone tools/vendor/drone
copy tools\vendor\drone\weights\drone-v2.onnx models\drone_v2.onnx
```

**4. Sections**

```powershell
git clone --recurse-submodules https://github.com/ASLP-lab/SongFormer tools/vendor/SongFormer
cd tools/vendor/SongFormer/src/SongFormer
uv run --project ../../../.. utils/fetch_pretrained.py
cd ../../../../..
uv run --project tools tools/export/export_songformer.py
```

## Use it

1. Start `sinter.exe` and make a new project.
2. Drop in some MP3, WAV or FLAC files. A song takes about three minutes to prepare on an RTX 5050, and only the first time.
3. Choose the songs you want, then press pads on the Jam page. Space plays and stops.

Press F1 in the app for all keys. Your library is kept in `%LOCALAPPDATA%\Sinter`, projects in `Documents\Sinter` and recordings in `Music\Sinter`. Sinter never changes your original files.

## How it is built

Sinter is C++20 with JUCE (audio), SDL3 and Dear ImGui (window and controls), ONNX Runtime (models), Signalsmith Stretch (tempo and pitch) and SQLite (library). Heavy work happens ahead of time on other threads, so the audio callback never waits, allocates or locks.

| Folder | What is in it |
| --- | --- |
| `src/` | The app, one small library per folder, each with its own README |
| `tests/` | C++ tests: `build\release\bin\sinter_tests.exe` |
| `tools/` | Build scripts, and Python tools that convert the models and check them against the originals |
| `site/` | The showcase website with the browser demo |
| `installer/` | The Windows setup wizard (Inno Setup), built with `tools/build_installer.ps1`. It installs the app and downloads the models |
| `docs/` | [The design](docs/DESIGN.md): how it works and why |

## Licence

Sinter's code is under the [GNU AGPL v3](LICENSE). Code, fonts, libraries and models by others keep their own licences, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

**MuQ, one of the section models, is for non-commercial use only**, so Sinter with that model is too. The licence of the Demucs weights is not clear, its author says.

The app comes with no music. Use songs you have the right to use, and check the rights before you share a mix.

## Credits

Thanks to the people behind Mel-Band RoFormer, Demucs, Beat This!, drone, SongFormer, MuQ and MusicFM, and to the authors of the libraries and fonts Sinter uses.
