#include "analysis/section_model.h"

#include <stdexcept>

namespace sinter::analysis {

namespace {

std::unique_ptr<separation::OnnxModel> openModel(const std::filesystem::path& path, separation::DevicePreference device,
                                                 const separation::SharedGpuPool* pool)
{
    std::string error;
    auto model = separation::OnnxModel::open(path, device, error, pool);
    if (!model) throw std::runtime_error(error);
    return model;
}

}  // namespace

SectionModel::SectionModel(const std::filesystem::path& modelsDir, separation::DevicePreference device)
{
    // Without a working GPU, making the pool would end the program, so a small model tries it first.
    if (device == separation::DevicePreference::Auto &&
        openModel(modelsDir / "songformer_muq_mel.onnx", device, nullptr)->device() != separation::Device::Gpu)
        device = separation::DevicePreference::CpuOnly;
    if (device == separation::DevicePreference::Auto) {
        try {
            pool_ = std::make_unique<separation::SharedGpuPool>();
        } catch (const std::exception&) {
            // The models then share nothing, which only costs memory.
        }
    }
    const auto* pool = pool_.get();
    for (auto [name, e] : {std::pair{"muq", &muq_}, std::pair{"musicfm", &musicfm_}}) {
        const std::string stem = std::string("songformer_") + name;
        e->mel = openModel(modelsDir / (stem + "_mel.onnx"), device, pool);
        e->front = openModel(modelsDir / (stem + "_front.onnx"), device, pool);
        e->encoder = openModel(modelsDir / (stem + "_encoder.onnx"), device, pool);
    }
    head_ = openModel(modelsDir / "songformer_head.onnx", device, pool);
}

SectionModel::~SectionModel()
{
    // The models go before the pool they draw from.
    head_.reset();
    for (Encoder* e : {&muq_, &musicfm_}) e->mel.reset(), e->front.reset(), e->encoder.reset();
}

EncoderNetworks SectionModel::encoderNetworks(Encoder& e)
{
    const int bands = config_.melBands;
    const int width = config_.width;
    EncoderNetworks n;
    n.mel = [&e, bands](std::span<const float> wave, int& frames) {
        const int64_t shape[] = {1, static_cast<int64_t>(wave.size())};
        const separation::TensorView input{shape, wave};
        auto out = e.mel->run(std::span(&input, 1));
        if (out.at(0).shape.size() != 3 || out[0].shape[1] != bands) throw std::runtime_error("sections: unexpected mel shape");
        frames = static_cast<int>(out[0].shape[2]);
        return std::move(out[0].data);
    };
    n.front = [&e, bands](std::span<const float> mel, int frames, int& steps) {
        const int64_t shape[] = {1, bands, frames};
        const separation::TensorView input{shape, mel};
        auto out = e.front->run(std::span(&input, 1));
        steps = static_cast<int>(out.at(0).shape.at(1));
        return std::move(out[0].data);
    };
    n.encoder = [&e, width](std::span<const float> hidden, int steps) {
        const int64_t shape[] = {1, steps, width};
        const separation::TensorView input{shape, hidden};
        auto out = e.encoder->run(std::span(&input, 1));
        return std::move(out.at(0).data);
    };
    return n;
}

SectionNetworks SectionModel::networks()
{
    SectionNetworks nets;
    nets.muq = encoderNetworks(muq_);
    nets.musicfm = encoderNetworks(musicfm_);
    nets.head = [this](std::span<const float> embeddings, int steps, std::vector<float>& boundary, std::vector<float>& labels) {
        const int64_t shape[] = {1, steps, 4 * static_cast<int64_t>(config_.width)};
        const separation::TensorView input{shape, embeddings};
        auto out = head_->run(std::span(&input, 1));
        boundary = std::move(out.at(0).data);
        labels = std::move(out.at(1).data);
        if (labels.size() != boundary.size() * config_.labels.size()) throw std::runtime_error("sections: unexpected head shape");
    };
    return nets;
}

std::vector<Section> SectionModel::find(std::span<const float> mono24k) { return findSections(mono24k, networks(), config_); }

std::vector<Section> SectionModel::find(const separation::Planar& channels, double sampleRate)
{
    const std::vector<float> mono = sectionInput(channels, sampleRate, config_);
    return find(mono);
}

}  // namespace sinter::analysis
