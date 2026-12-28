# Third-party notices

## Code adapted in this repository

| Files | From | Copyright |
| --- | --- | --- |
| `tools/export/roformer/` | [lucidrains/BS-RoFormer](https://github.com/lucidrains/BS-RoFormer) (MIT), as used with Kimberley Jensen's [Mel-Band RoFormer vocal model](https://github.com/KimberleyJensen/Mel-Band-Roformer-Vocal-Model) | Copyright (c) 2023 Phil Wang |
| `tools/export/htdemucs_core.py` | [Demucs](https://github.com/adefossez/demucs) 4.0.1 (MIT) | Copyright (c) Meta Platforms, Inc. and affiliates. |

Both are under the MIT License:

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Fonts

The fonts in `assets/fonts` and `site/public/fonts` keep their own licences, which are next to them: the SIL Open Font License, and the Apache License 2.0 for Permanent Marker.

## Demo clips

The clips in `site/public/audio` are short excerpts of songs by Daft Punk, used only to demonstrate the app. All rights belong to their owners. Sinter's licence does not cover them.

## Downloaded by the build, not in this repository

| Library | Licence |
| --- | --- |
| [JUCE](https://github.com/juce-framework/JUCE) | AGPLv3 (or commercial) |
| [SDL](https://github.com/libsdl-org/SDL) | zlib |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT |
| [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) and [Linear](https://github.com/Signalsmith-Audio/linear) | MIT |
| [ONNX Runtime](https://github.com/microsoft/onnxruntime) | MIT |
| [SQLite](https://www.sqlite.org) | Public domain |
| [doctest](https://github.com/doctest/doctest) | MIT |
| NVIDIA cuDNN and CUDA Toolkit libraries | NVIDIA's own licence terms |

## Models, not in this repository

| Model | Used for | Licence of the weights |
| --- | --- | --- |
| [Mel-Band RoFormer](https://huggingface.co/KimberleyJSN/melbandroformer) by Kimberley Jensen | Vocals | MIT |
| [HT Demucs](https://github.com/adefossez/demucs), fine-tuned and 6-stem | Drums, bass, other, guitar, piano | Code is MIT. Its author says the [licence of the weights is not clear](https://github.com/adefossez/demucs#license), and probably non-commercial for the 6-stem model |
| [Beat This!](https://github.com/CPJKU/beat_this) | Beats and Beat 1 | MIT |
| [drone](https://github.com/lvndry/drone) | Key | MIT |
| [SongFormer](https://github.com/ASLP-lab/SongFormer) | Song sections | CC BY 4.0 |
| [MuQ](https://github.com/tencent-ailab/MuQ), used by SongFormer | Song sections | CC BY-NC 4.0: **non-commercial use only** |
| [MusicFM](https://huggingface.co/minzwon/MusicFM), used by SongFormer | Song sections | MIT |
