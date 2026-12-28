# separation

Splits a song into four stems (vocals, drums, bass, other), and optionally guitar and piano
out of "other", with the exported ONNX networks in `models/` (see `docs/DESIGN.md`, Analysis pipeline, step 2). Everything here runs on
background threads, never on the audio thread. ONNX Runtime is used here only, and never
appears in this module's public headers.

| File | What it is |
| --- | --- |
| `stem_splitter.h/.cpp` | `StemSplitter::split` (RoFormer, Mel-Band Kim by default -> vocals, htdemucs_ft -> drums, bass, other) and `splitSix` (htdemucs_6s on the instrumental, then `wienerShare` of "other" into other, guitar, piano). |
| `roformer.h/.cpp`, `demucs.h/.cpp` | The host code around each network: chunks, spectrograms, overlap-add. |
| `stft.h/.cpp`, `planar.h` | STFT and inverse STFT; audio as one vector per channel. |
| `model_config.h/.cpp` | The settings the exporters write next to each network (`models/*.json`). |
| `wiener_share.h/.cpp` | `wienerShare`: splits one stem among parts by soft masks from estimates of those parts (block-wise STFT; the parts add up to the stem). |
| `onnx_model.h/.cpp` | `OnnxModel`: opens one `.onnx` network on the GPU (CUDA, TF32 off, memory pattern off), falling back to the CPU, and runs it on float tensors. |

The GPU path needs these DLLs next to the program; `cmake/OnnxRuntime.cmake` copies them
into `build/<preset>/bin`: `onnxruntime*.dll`, cuDNN 9 for CUDA 13 (`cudnn*64_9.dll`) and
cuBLAS from the CUDA 13 Toolkit (`cublas64_13.dll`, `cublasLt64_13.dll`).
