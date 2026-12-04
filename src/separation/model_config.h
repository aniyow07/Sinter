#pragma once

// Reads the settings the export scripts write next to each model
// (models/mel_band_roformer_kim.json, models/htdemucs_ft.json). Throws std::runtime_error
// with a readable message if a file is missing or malformed.

#include "separation/demucs.h"
#include "separation/roformer.h"

#include <filesystem>
#include <vector>

namespace sinter::separation {

struct RoformerModel {
    RoformerConfig config;
    std::filesystem::path onnx;
};

struct DemucsBagModel {
    struct Network {
        std::filesystem::path onnx;
        std::vector<float> weights;  // one per source: how much this network counts for it
    };
    DemucsConfig config;
    std::vector<Network> networks;
};

RoformerModel loadRoformerModel(const std::filesystem::path& json);
DemucsBagModel loadDemucsBagModel(const std::filesystem::path& json);

}  // namespace sinter::separation
