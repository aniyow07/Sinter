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

class OnnxModel {
public:
    // Opens `path`. Returns nullptr and sets `error` if the model cannot be opened at all.
    // If the GPU was wanted but failed, the model opens on the CPU and gpuError() says why.
    static std::unique_ptr<OnnxModel> open(const std::filesystem::path& path,
                                           DevicePreference preference, std::string& error);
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
