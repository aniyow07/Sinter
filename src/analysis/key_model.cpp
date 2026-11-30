#include "analysis/key_model.h"

#include "analysis/beat_tracker.h"  // beatInput: the same mono 22050 Hz input

#include <stdexcept>

namespace sinter::analysis {

KeyModel::KeyModel(const std::filesystem::path& modelsDir)
{
    std::string error;
    model_ = separation::OnnxModel::open(modelsDir / "drone_v2.onnx", separation::DevicePreference::CpuOnly, error);
    if (!model_) throw std::runtime_error(error);
}

KeyNetwork KeyModel::network()
{
    return [this](std::span<const float> features, int frames) {
        const int64_t shape[] = {1, kCqtCoreBins, frames};
        const separation::TensorView input{shape, features};
        auto outputs = model_->run(std::span(&input, 1));
        const auto& logits = outputs.at(0).data;
        if (logits.size() != 24) throw std::runtime_error("key network returned the wrong number of keys");
        std::array<float, 24> out{};
        std::copy(logits.begin(), logits.end(), out.begin());
        return out;
    };
}

KeyResult KeyModel::detect(std::span<const float> mono22k) { return detectKey(mono22k, network()); }

KeyResult KeyModel::detect(const separation::Planar& channels, double sampleRate)
{
    static_assert(kKeySampleRate == BeatConfig{}.sampleRate);
    const std::vector<float> mono = beatInput(channels, sampleRate);
    return detect(mono);
}

}  // namespace sinter::analysis
