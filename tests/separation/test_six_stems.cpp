// The 6-stem split: wienerShare (sharing "other" out by masks), and the exported htdemucs_6s
// network on the GPU against PyTorch (golden data from tools/export/golden_htdemucs_6s.py;
// skipped when it or models/htdemucs_6s.onnx is missing).

#include "separation/demucs.h"
#include "separation/model_config.h"
#include "separation/onnx_model.h"
#include "separation/wiener_share.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>

using namespace sinter::separation;

namespace {

constexpr double kRate = 44100.0;

Planar sine(double hz, double amplitude, size_t length)
{
    Planar x(2, std::vector<float>(length));
    for (size_t i = 0; i < length; ++i) {
        const auto v = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
        x[0][i] = v;
        x[1][i] = 0.5f * v;
    }
    return x;
}

Planar add(const Planar& a, const Planar& b)
{
    Planar r = a;
    for (size_t c = 0; c < r.size(); ++c)
        for (size_t i = 0; i < r[c].size(); ++i) r[c][i] += b[c][i];
    return r;
}

// Difference relative to the reference, in dB, over [from, to) of every channel.
double relativeDb(const Planar& got, const Planar& want, size_t from = 0, size_t to = SIZE_MAX)
{
    double diff = 0.0, ref = 0.0;
    for (size_t c = 0; c < want.size(); ++c)
        for (size_t i = from; i < std::min(to, want[c].size()); ++i) {
            const double d = static_cast<double>(got[c][i]) - want[c][i];
            diff += d * d;
            ref += static_cast<double>(want[c][i]) * want[c][i];
        }
    return 10.0 * std::log10(diff / ref + 1e-30);
}

double relativeDb(std::span<const float> got, std::span<const float> want)
{
    double diff = 0.0, ref = 0.0;
    for (size_t i = 0; i < want.size(); ++i) {
        const double d = static_cast<double>(got[i]) - want[i];
        diff += d * d;
        ref += static_cast<double>(want[i]) * want[i];
    }
    return 10.0 * std::log10(diff / ref);
}

std::filesystem::path repo() { return SINTER_SOURCE_DIR; }

std::vector<float> readGolden(const char* name)
{
    const auto path = repo() / "data" / "golden" / "separation" / (std::string(name) + ".f32");
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<float> data(std::filesystem::file_size(path) / sizeof(float));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(float)));
    return data;
}

}  // namespace

TEST_CASE("wienerShare gives each part what its estimate holds, and the parts add up to the source")
{
    // 15 s: several blocks. A low and a high sine; the estimates are each sine, a little off in level.
    const size_t length = static_cast<size_t>(15.0 * kRate);
    const Planar low = sine(110.0, 0.3, length), high = sine(3000.0, 0.2, length);
    const Planar source = add(low, high);
    const Planar lowEstimate = sine(110.0, 0.25, length), highEstimate = sine(3000.0, 0.3, length);
    const Planar* estimates[] = {&lowEstimate, &highEstimate};
    std::vector<Planar> parts;
    REQUIRE(wienerShare(source, estimates, parts));
    REQUIRE(parts.size() == 2);
    const double sum = relativeDb(add(parts[0], parts[1]), source);
    const double lowDb = relativeDb(parts[0], low, 4096, length - 4096);
    const double highDb = relativeDb(parts[1], high, 4096, length - 4096);
    MESSAGE("sum vs source " << sum << " dB, low part vs low sine " << lowDb << " dB, high " << highDb << " dB");
    CHECK(sum < -100.0);    // float rounding only
    CHECK(lowDb < -40.0);   // each part is its own sine (Hann leakage is all that mixes them)
    CHECK(highDb < -40.0);
}

TEST_CASE("wienerShare: silent estimates give everything to the first part; short songs work")
{
    const size_t length = 1000;  // shorter than one FFT
    const Planar source = sine(440.0, 0.5, length);
    const Planar silent(2, std::vector<float>(length, 0.0f));
    const Planar* estimates[] = {&silent, &silent, &silent};
    std::vector<Planar> parts;
    REQUIRE(wienerShare(source, estimates, parts));
    REQUIRE(parts.size() == 3);
    CHECK(relativeDb(parts[0], source) < -100.0);
    for (size_t k = 1; k < 3; ++k)
        for (const auto& channel : parts[k])
            for (const float v : channel) REQUIRE(v == 0.0f);
    const Planar wrong(2, std::vector<float>(length + 1, 0.0f));
    const Planar* bad[] = {&wrong};
    CHECK_THROWS(wienerShare(source, bad, parts));
}

TEST_CASE("htdemucs_6s on the GPU matches PyTorch on one chunk")
{
    const auto json = repo() / "models" / "htdemucs_6s.json";
    const auto golden = repo() / "data" / "golden" / "separation" / "six_chunk.f32";
    if (!std::filesystem::exists(json) || !std::filesystem::exists(golden)) return;
    const DemucsBagModel bag = loadDemucsBagModel(json);
    const DemucsConfig& config = bag.config;
    REQUIRE(config.sources == std::vector<std::string>{"drums", "bass", "other", "vocals", "guitar", "piano"});
    REQUIRE(bag.networks.size() == 1);

    // Host code: our spectrogram of the chunk is the Python one.
    const auto chunkData = readGolden("six_chunk");
    DemucsChunk chunk(config);
    std::vector<float> mag;
    chunk.inputs(chunkData, mag);
    const double magDb = relativeDb(mag, readGolden("six_mag"));
    CHECK(magDb < -100.0);

    std::string error;
    auto model = OnnxModel::open(bag.networks[0].onnx, DevicePreference::Auto, error);
    REQUIRE_MESSAGE(model != nullptr, error);
    CHECK_MESSAGE(model->device() == Device::Gpu, "fell back to the CPU: " << model->gpuError());
    const int64_t mixShape[] = {1, config.channels, config.segmentSamples};
    const int64_t magShape[] = {1, 2 * config.channels, config.bins(), config.frames()};
    const TensorView inputs[] = {{mixShape, chunkData}, {magShape, mag}};
    model->run(inputs);  // CUDA warm-up
    const auto t0 = std::chrono::steady_clock::now();
    const auto outputs = model->run(inputs);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(outputs.size() == 2);
    const double freqDb = relativeDb(outputs[0].data, readGolden("six_freq_out"));
    const double timeDb = relativeDb(outputs[1].data, readGolden("six_time_out"));

    std::vector<float> stems;
    chunk.outputs(outputs[0].data, outputs[1].data, stems);
    const auto want = readGolden("six_stems");
    REQUIRE(stems.size() == want.size());
    const size_t perStem = want.size() / 6;
    std::string perSource;
    double worst = -300.0;
    for (size_t s = 0; s < 6; ++s) {
        const double d = relativeDb(std::span(stems).subspan(s * perStem, perStem), std::span(want).subspan(s * perStem, perStem));
        worst = std::max(worst, d);
        perSource += " " + config.sources[s] + " " + std::to_string(d).substr(0, 6);
    }
    MESSAGE((model->device() == Device::Gpu ? "GPU" : "CPU") << " chunk " << seconds << " s; vs PyTorch CPU: mag "
            << magDb << " dB, freq out " << freqDb << " dB, time out " << timeDb << " dB; stems (dB):" << perSource);
    // GPU rounding moves htdemucs outputs by much more than the CPU's -60 dB pass mark
    // (CLAUDE.md: -25..-45 dB for whole songs in PyTorch); one chunk through ONNX with TF32 off
    // stays far below what can be heard.
    CHECK(freqDb < -50.0);
    CHECK(timeDb < -50.0);
    CHECK(worst < -50.0);
}
