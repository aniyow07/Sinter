#pragma once

// OnnxModel: one exported network (.onnx) opened with ONNX Runtime.
// Runs on the GPU (CUDA) when it can, otherwise on the CPU. Background threads only:
// opening takes seconds and running takes up to a few seconds per chunk.
// ONNX Runtime stays private to this module: this header does not include it.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace sinter::separation {

enum class Device { Gpu, Cpu };

// Where a model should run. Auto = GPU if it works, else CPU.
enum class DevicePreference { Auto, CpuOnly };

// A float tensor in row-major order.
struct Tensor {
    std::vector<int64_t> shape;
    std::vector<float> data;
};

// A borrowed float tensor (no copy) for inputs.
struct TensorView {
    std::span<const int64_t> shape;
    std::span<const float> data;
};

// One GPU memory pool shared by every model opened with it, for a set of networks that run one
// after another (SongFormer's seven): each session keeping its own pool held 8.3 GB for them on an
// 8 GB card, shared it is about 4.3 GB. cuDNN also picks its conv kernels by heuristic without a
// maximum-size scratch buffer in these sessions. The pool's memory goes back to the driver when
// this object and every model opened with it are gone. One pool at a time per process.
class SharedGpuPool {
public:
    // Only once a model has opened on the GPU: where CUDA cannot start, ONNX Runtime 1.32 ends the
    // whole program here instead of reporting it. Throws std::runtime_error if it fails otherwise.
    SharedGpuPool();
    ~SharedGpuPool();
    SharedGpuPool(const SharedGpuPool&) = delete;
    SharedGpuPool& operator=(const SharedGpuPool&) = delete;
};

class OnnxModel {
public:
    // Opens `path`. Returns nullptr and sets `error` if the model cannot be opened at all.
    // If the GPU was wanted but failed, the model opens on the CPU and gpuError() says why.
    // With `pool`, the GPU session takes its memory from that pool (keep the pool alive longer).
    static std::unique_ptr<OnnxModel> open(const std::filesystem::path& path,
                                           DevicePreference preference, std::string& error,
                                           const SharedGpuPool* pool = nullptr);
    ~OnnxModel();

    OnnxModel(const OnnxModel&) = delete;
    OnnxModel& operator=(const OnnxModel&) = delete;

    Device device() const;
    const std::string& gpuError() const;  // empty if the GPU worked or was not wanted

    const std::vector<std::string>& inputNames() const;
    const std::vector<std::string>& outputNames() const;

    // Runs the network: one view per input (in inputNames() order); returns every output
    // in outputNames() order. Throws std::runtime_error on a shape mismatch or runtime error.
    std::vector<Tensor> run(std::span<const TensorView> inputs);

private:
    struct Impl;
    explicit OnnxModel(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace sinter::separation
