#pragma once

// The drone key network (models/drone_v2.onnx) as a KeyNetwork. It is tiny (0.44 MB): it runs
// on the CPU, which avoids the GPU's start-up cost for a few milliseconds of work.

#include "analysis/key_detector.h"
#include "separation/onnx_model.h"
#include "separation/planar.h"

#include <filesystem>
#include <memory>

namespace sinter::analysis {

// Which model produced stored keys; change it when the model or the host code changes.
inline constexpr const char* kKeyModelVersion = "drone_v2/1";

class KeyModel {
public:
    // Opens modelsDir/drone_v2.onnx. Throws std::runtime_error.
    explicit KeyModel(const std::filesystem::path& modelsDir);

    // Mono audio at 22050 Hz -> key.
    KeyResult detect(std::span<const float> mono22k);
    // Any song -> key (downmix + resample first).
    KeyResult detect(const separation::Planar& channels, double sampleRate);

    KeyNetwork network();

private:
    std::unique_ptr<separation::OnnxModel> model_;
};

}  // namespace sinter::analysis
