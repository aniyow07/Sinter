# separation

Splits a song into four stems (vocals, drums, bass, other) with the exported ONNX
networks in `models/` (see `docs/DESIGN.md`, Analysis step 2). Everything here runs on
background threads, never on the audio thread. ONNX Runtime is used here only, and never
appears in this module's public headers.

| File | What it is |
| --- | --- |
| `onnx_model.h/.cpp` | `OnnxModel`: opens one `.onnx` network on the GPU (CUDA, TF32 off, memory pattern off), falling back to the CPU, and runs it on float tensors. |

The GPU path needs these DLLs next to the program; `cmake/OnnxRuntime.cmake` copies them
into `build/<preset>/bin`: `onnxruntime*.dll`, cuDNN 9 for CUDA 13 (`cudnn*64_9.dll`) and
cuBLAS from the CUDA 13 Toolkit (`cublas64_13.dll`, `cublasLt64_13.dll`).
