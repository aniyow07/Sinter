#include "analysis/beat_model.h"

#include <stdexcept>

namespace sinter::analysis {

BeatModel::BeatModel(const std::filesystem::path& modelsDir, separation::DevicePreference device)
{
    std::string error;
    model_ = separation::OnnxModel::open(modelsDir / "beat_this_final0.onnx", device, error);
    if (!model_) throw std::runtime_error(error);
}

BeatNetwork BeatModel::network()
{
    return [this](std::span<const float> spect, int frames, std::vector<float>& beat, std::vector<float>& downbeat) {
        const int64_t shape[] = {1, frames, config_.mels};
        const separation::TensorView input{shape, spect};
        auto outputs = model_->run(std::span(&input, 1));
        beat = std::move(outputs.at(0).data);
        downbeat = std::move(outputs.at(1).data);
    };
}

Beats BeatModel::track(std::span<const float> mono22k) { return trackBeats(mono22k, network(), config_); }

Beats BeatModel::track(const separation::Planar& channels, double sampleRate)
{
    const std::vector<float> mono = beatInput(channels, sampleRate, config_);
    return track(mono);
}

}  // namespace sinter::analysis
