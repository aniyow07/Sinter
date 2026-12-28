<p align="center">
  <img src="docs/images/banner.png" width="1280" alt="Sinter: play parts of different songs together, in time and in key">
</p>

<p align="center">
  <a href="https://github.com/aniyow07/Sinter/releases"><img src="docs/images/key-download.png" height="44" alt="Download for Windows"></a>&nbsp;
  <a href="https://aniyow07.github.io/Sinter/"><img src="docs/images/key-demo.png" height="44" alt="Play the demo in the browser"></a>&nbsp;
  <a href="https://www.youtube.com/watch?v=GYJm41g2cJM"><img src="docs/images/key-video.png" height="44" alt="Watch the video"></a>
</p>

Sinter is a Windows app for making mashups from your own music. Give it a song and it splits it into vocals, drums, bass and other on your graphics card. Then you play the drums of one song under the vocals of another, and everything stays on one tempo and in one key.

![The Jam page: songs as rows, stems as columns, lit pads are playing](docs/images/jam.png)

**Made with Sinter:** [Flashing Lights x Agats Remix](https://www.youtube.com/watch?v=UYV-t53BpUU) and [Crying for rain x Phut hon](https://www.youtube.com/watch?v=POdYI-leEHk), on YouTube.

## How it works

![Vocals and drums of song A and bass and other of song B, lined up on the same bars at 120 BPM in F sharp minor](docs/images/parts.png)

1. **Split.** Each song becomes four stems, or six with guitar and piano. This happens once per song, on your PC.
2. **Line up.** Sinter finds the beats, the key and the sections, then stretches and shifts every part to fit. You can correct anything it gets wrong.
3. **Jam.** Every pad is one part of one song. Press it and it comes in on the next bar line, without a click.

## What you can do with it

- **Mix by section:** the drums from one song's chorus under another song's verse.
- **Find what fits.** Sinter suggests parts that match what is playing, and Shuffle picks a new combination for you.
- **Save scenes,** up to eight, and switch the whole mix at once or let them play in order.
- **Hold an effect.** There are 21, such as stutter, tape stop, echo and filter sweeps.
- **Record or export** to WAV or FLAC.

## Install

Sinter needs 64-bit Windows. An NVIDIA RTX card with driver 580 or newer is strongly recommended: without one, splitting a single song can take about an hour.

1. Download `SinterSetup.exe` from [Releases](https://github.com/aniyow07/Sinter/releases) and run it. It needs no administrator rights and downloads the models for you, up to about 4.5 GB.
2. Make a new project and drop in some MP3, WAV or FLAC files. A song takes about three minutes to prepare on an RTX 5050, and only the first time.
3. Choose the songs you want, then press pads on the Jam page. Space plays and stops, F1 shows all keys.

> [!NOTE]
> Version 0.1.0 is a test release that has only been tried on the PC it was made on. The setup is not signed, so Windows may warn about an unknown publisher: choose "More info", then "Run anyway".

Your library is kept in `%LOCALAPPDATA%\Sinter`, projects in `Documents\Sinter` and recordings in `Music\Sinter`. Sinter never changes your original files.

## Under the hood

Sinter is native C++20, with no browser inside and no cloud.

- **Audio that never waits.** Stretching and pitch shifting happen ahead of time on another thread. The audio callback only mixes: it never allocates, locks or reads a file, and debug builds stop if it allocates.
- **Models without Python.** The networks run in C++ through ONNX Runtime, and each exported one is checked against its PyTorch original.
- **Two models for cleaner stems.** Mel-Band RoFormer takes out the vocals, then HT Demucs splits the rest.
- **Beats that hold for a whole song.** Beat This! finds the beats, and Sinter's own bar decoder keeps Beat 1 from slipping.

| Part | Built with |
| --- | --- |
| Audio | JUCE, Signalsmith Stretch |
| Window and controls | SDL3, Dear ImGui |
| Models | ONNX Runtime, CUDA |
| Library | SQLite |

[The design document](docs/DESIGN.md) explains how it works and why.

<details>
<summary><b>What is in each folder</b></summary>

| Folder | What is in it |
| --- | --- |
| `src/` | The app, one small library per folder, each with its own README |
| `tests/` | C++ tests: `build\release\bin\sinter_tests.exe` |
| `tools/` | Build scripts, and Python tools that convert the models and check them against the originals |
| `site/` | The showcase website with the browser demo |
| `installer/` | The Windows setup wizard (Inno Setup), built with `tools/build_installer.ps1`. It installs the app and downloads the models |
| `docs/` | [The design](docs/DESIGN.md): how it works and why |

</details>

## Build it yourself

You only need this to work on Sinter. To use it, [install it](#install).

<details>
<summary><b>What you need</b></summary>

- Windows, 64-bit, with an NVIDIA RTX GPU. It is developed on a card with 8 GB of memory. Without a usable GPU it falls back to the CPU, which is much slower.
- [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/) with the C++ workload, including CMake 4.0 or newer and Ninja
- [CUDA Toolkit 13](https://developer.nvidia.com/cuda-downloads)
- [uv](https://docs.astral.sh/uv/) and Git, to prepare the models
- About 5 GB of disk space for the models, plus several more for the build and the Python packages

</details>

<details>
<summary><b>Build the app</b></summary>

```powershell
git clone https://github.com/aniyow07/Sinter.git
cd Sinter
powershell -File tools\build.ps1 -Preset release
```

The first build downloads the libraries it needs. The app is then at `build\release\bin\sinter.exe`. It reads its fonts and models from this folder, so keep the folder where it is.

</details>

<details>
<summary><b>Get the models</b></summary>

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

</details>

## Licence

Sinter's code is under the [GNU AGPL v3](LICENSE). Code, fonts, libraries and models by others keep their own licences, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

**MuQ, one of the section models, is for non-commercial use only**, so Sinter with that model is too. The licence of the Demucs weights is not clear, its author says.

The app comes with no music. Use songs you have the right to use, and check the rights before you share a mix.

## Credits

Thanks to the people behind Mel-Band RoFormer, Demucs, Beat This!, drone, SongFormer, MuQ and MusicFM, and to the authors of the libraries and fonts Sinter uses.
