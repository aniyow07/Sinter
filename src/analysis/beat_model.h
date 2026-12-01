#pragma once

// The Beat This! ONNX network (models/beat_this_final0.onnx) as a BeatNetwork.

#include "analysis/beat_tracker.h"
#include "separation/onnx_model.h"

#include <filesystem>
#include <memory>

namespace sinter::analysis {

// Which model produced stored beats; change it when the model or the host code changes.
inline constexpr const char* kBeatModelVersion = "beat_this_final0/2 + bar decoder";

class BeatModel {
public:
    // Opens modelsDir/beat_this_final0.onnx (GPU if possible). Throws std::runtime_error.
    explicit BeatModel(const std::filesystem::path& modelsDir,
                       separation::DevicePreference device = separation::DevicePreference::Auto);

    // Mono audio at 22050 Hz -> beats.
    Beats track(std::span<const float> mono22k);
    // Any song -> beats (downmix + resample first).
    Beats track(const separation::Planar& channels, double sampleRate);

    BeatNetwork network();

private:
    std::unique_ptr<separation::OnnxModel> model_;
    BeatConfig config_;
};

}  // namespace sinter::analysis
