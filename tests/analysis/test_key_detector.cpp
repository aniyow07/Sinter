// drone key host code: tuning, CQT on test tones, and the golden data from
// tools/export/parity_drone.py (skipped if data/golden/key or models/drone_v2.onnx is missing).

#include "analysis/key_detector.h"
#include "analysis/key_model.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>

using namespace sinter::analysis;
namespace fs = std::filesystem;

namespace {

fs::path repo() { return fs::path(SINTER_SOURCE_DIR); }

std::vector<float> readF32(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<float> data(fs::file_size(path) / sizeof(float));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(float)));
    return data;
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

// A chord of sines (Hz), `seconds` long at 22050 Hz.
std::vector<float> tones(std::initializer_list<double> freqs, double seconds)
{
    std::vector<float> x(static_cast<size_t>(seconds * kKeySampleRate));
    for (size_t i = 0; i < x.size(); ++i)
        for (const double f : freqs)
            x[i] += static_cast<float>(0.2 * std::sin(2.0 * std::numbers::pi * f * static_cast<double>(i) / kKeySampleRate));
    return x;
}

std::vector<fs::path> goldenSongs()
{
    std::vector<fs::path> songs;
    const fs::path dir = repo() / "data" / "golden" / "key";
    if (fs::is_directory(dir))
        for (const auto& entry : fs::directory_iterator(dir))
            if (entry.is_directory()) songs.push_back(entry.path());
    return songs;
}

}  // namespace

TEST_CASE("key names: class = tonic * 2 + minor")
{
    CHECK(keyName(0) == "C major");
    CHECK(keyName(1) == "C minor");
    CHECK(keyName(19) == "A minor");
    CHECK(keyName(20) == "A# major");
    CHECK(keyName(24) == "?");
}

TEST_CASE("pitch tuning: the most common offset from the nearest semitone")
{
    std::vector<double> freqs;
    for (int k = 0; k < 24; ++k) freqs.push_back(220.0 * std::pow(2.0, (k + 0.2) / 12.0));
    freqs.push_back(300.0);  // one stray value does not move the peak
    CHECK(pitchTuning(freqs, 12) == doctest::Approx(0.2));
    CHECK(pitchTuning(freqs, 24) == doctest::Approx(0.4));
    CHECK(pitchTuning(std::vector<double>{}, 12) == 0.0);
}

TEST_CASE("tuning of a chord 30 cents sharp")
{
    const double up = std::pow(2.0, 0.30 / 12.0);
    const double a = 220.0 * up;  // A minor chord, equal tempered
    const auto x = tones({a, a * std::pow(2.0, 3 / 12.0), a * std::pow(2.0, 7 / 12.0), 2 * a}, 5.0);
    CHECK(std::abs(tuningCents(x) - 30.0) <= 3.0);  // histogram of interpolated STFT peaks
}

TEST_CASE("CQT: a 440 Hz tone peaks in the A4 bin")
{
    const CqtKernel kernel(0.0);
    CHECK(kernel.fftSize() == 32768);
    const auto x = tones({440.0}, 5.0);
    const auto cqt = kernel.transform(x);
    const int frames = 1 + static_cast<int>(x.size()) / kCqtHop;
    REQUIRE(cqt.size() == static_cast<size_t>(kCqtBins) * frames);
    // A4 is 45 semitones above C1, and bin 0 is 4 semitones below C1: (45 + 4) * 2 = 98.
    const int t = frames / 2;
    int best = 0;
    for (int b = 0; b < kCqtBins; ++b)
        if (cqt[static_cast<size_t>(b) * frames + t] > cqt[static_cast<size_t>(best) * frames + t]) best = b;
    CHECK(best == 98);
}

TEST_CASE("golden: tuning, CQT and key match the Python host code")
{
    const auto songs = goldenSongs();
    if (songs.empty()) {
        MESSAGE("skipped: no data/golden/key (run tools/export/parity_drone.py)");
        return;
    }
    const fs::path models = repo() / "models";
    const bool haveModel = fs::exists(models / "drone_v2.onnx");
    std::unique_ptr<KeyModel> model;
    if (haveModel) model = std::make_unique<KeyModel>(models);

    for (const auto& song : songs) {
        const auto mono = readF32(song / "mono22k.f32");
        const auto wantTuning = readF32(song / "tuning.f32");
        const auto wantCqt = readF32(song / "cqt.f32");
        const auto wantProbs = readF32(song / "probs.f32");

        const double cents = tuningCents(mono);
        CHECK(cents == doctest::Approx(wantTuning.at(0)).epsilon(0.0001));

        const auto cqt = CqtKernel(cents / 50.0).transform(mono);
        const int frames = static_cast<int>(cqt.size() / kCqtBins);
        const std::span<const float> core(cqt.data() + static_cast<size_t>(kCqtPadBins) * frames,
                                          static_cast<size_t>(kCqtCoreBins) * frames);
        REQUIRE(core.size() == wantCqt.size());
        const double cqtDb = relativeDb(core, wantCqt);
        CHECK(cqtDb < -60.0);

        if (!model) continue;
        const auto start = std::chrono::steady_clock::now();
        const KeyResult key = model->detect(mono);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        int wantKey = 0;
        float diff = 0.0f;
        for (int i = 0; i < 24; ++i) {
            if (wantProbs[static_cast<size_t>(i)] > wantProbs[static_cast<size_t>(wantKey)]) wantKey = i;
            diff = std::max(diff, std::abs(key.probabilities[static_cast<size_t>(i)] - wantProbs[static_cast<size_t>(i)]));
        }
        MESSAGE(song.filename().string() << ": " << keyName(key.key) << " " << key.confidence << " (want "
                                         << keyName(wantKey) << "), tuning " << cents << " cents, CQT " << cqtDb
                                         << " dB, max prob diff " << diff << ", " << seconds << " s");
        CHECK(key.key == wantKey);
        CHECK(diff < 0.01f);
    }
}
