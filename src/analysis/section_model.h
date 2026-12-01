#pragma once

// SongFormer's seven ONNX networks (models/songformer_*.onnx, see tools/export/export_songformer.py)
// as SectionNetworks, all on one shared GPU memory pool. About 2.3 GB of weights and 4.3 GB of
// GPU memory while it runs, so open it for an analysis and let it go afterwards: the pool's
// memory is returned when the SectionModel is destroyed.

#include "analysis/section_finder.h"
#include "separation/onnx_model.h"

#include <filesystem>
#include <memory>

namespace sinter::analysis {

// Which model produced stored sections; change it when the model or the host code changes.
inline constexpr const char* kSectionModelVersion = "songformer/1";

class SectionModel {
public:
    // Opens the seven networks from modelsDir (GPU if possible). Throws std::runtime_error.
    explicit SectionModel(const std::filesystem::path& modelsDir,
                          separation::DevicePreference device = separation::DevicePreference::Auto);
    ~SectionModel();

    // Mono audio at 24 kHz -> sections.
    std::vector<Section> find(std::span<const float> mono24k);
    // Any song -> sections (downmix + resample first).
    std::vector<Section> find(const separation::Planar& channels, double sampleRate);

    SectionNetworks networks();
    const SectionConfig& config() const { return config_; }

private:
    struct Encoder {
        std::unique_ptr<separation::OnnxModel> mel, front, encoder;
    };
    EncoderNetworks encoderNetworks(Encoder& e);

    std::unique_ptr<separation::SharedGpuPool> pool_;  // first: outlives the models
    Encoder muq_, musicfm_;
    std::unique_ptr<separation::OnnxModel> head_;
    SectionConfig config_;
};

}  // namespace sinter::analysis
