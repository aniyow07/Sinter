// OnnxModel smoke tests on the real exported networks in models/ (not committed).
// Skipped when the model file is missing. The GPU test also reports the speed of one chunk.

#include "separation/onnx_model.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>

using namespace sinter::separation;

namespace {

std::filesystem::path modelPath(const char* name)
{
    return std::filesystem::path(SINTER_SOURCE_DIR) / "models" / name;
}

// Runs htdemucs_ft_drums on one segment of a quiet sine and checks the output shapes.
void runDemucsSegment(OnnxModel& model)
{
    const int64_t samples = 343980, bins = 2048, frames = 336;
    std::vector<float> mix(2 * samples);
    for (int64_t i = 0; i < samples; ++i) {
        const float v = 0.1f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 44100.0f);
        mix[i] = v;
        mix[samples + i] = v;
    }
    std::vector<float> mag(4 * bins * frames, 0.0f);
    const int64_t mixShape[] = {1, 2, samples};
    const int64_t magShape[] = {1, 4, bins, frames};
    const TensorView inputs[] = {{mixShape, mix}, {magShape, mag}};

    const auto start = std::chrono::steady_clock::now();
    const auto outputs = model.run(inputs);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    MESSAGE((model.device() == Device::Gpu ? "GPU" : "CPU") << " segment: " << seconds << " s");

    REQUIRE(outputs.size() == 2);
    CHECK(outputs[0].shape == std::vector<int64_t>{1, 4, 4, bins, frames});
    CHECK(outputs[1].shape == std::vector<int64_t>{1, 4, 2, samples});
    bool finite = true;
    for (float v : outputs[1].data) finite = finite && std::isfinite(v);
    CHECK(finite);
}

}  // namespace

TEST_CASE("OnnxModel reports a missing model")
{
    std::string error;
    CHECK(OnnxModel::open(modelPath("does_not_exist.onnx"), DevicePreference::CpuOnly, error) == nullptr);
    CHECK(!error.empty());
}

TEST_CASE("OnnxModel runs htdemucs_ft_drums on the GPU")
{
    const auto path = modelPath("htdemucs_ft_drums.onnx");
    if (!std::filesystem::exists(path)) return;

    std::string error;
    auto model = OnnxModel::open(path, DevicePreference::Auto, error);
    REQUIRE_MESSAGE(model != nullptr, error);
    CHECK(model->inputNames() == std::vector<std::string>{"mix", "mag"});
    CHECK(model->outputNames() == std::vector<std::string>{"freq_out", "time_out"});
    CHECK_MESSAGE(model->device() == Device::Gpu, "fell back to the CPU: " << model->gpuError());

    runDemucsSegment(*model);  // first run includes CUDA warm-up
    runDemucsSegment(*model);
}
