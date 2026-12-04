// sinter_split: song -> stems with the C++ separation pipeline, for timing and exactness tests.
//
//   sinter_split <song> [--out <dir>] [--seconds N] [--cpu] [--six] [--vocals <model>]
//
// Decodes the song, converts it to 44.1 kHz stereo, runs StemSplitter::split with the
// models in <repo>/models, and writes vocals.wav, drums.wav, bass.wav, other.wav
// (32-bit float) to --out (default data/stems/<song name>/). --six then runs the 6-stem split
// (StemSplitter::splitSix on the song minus vocals) and also writes guitar.wav and piano.wav,
// with other.wav what is left of "other". --vocals picks the vocal model (models/<model>.json,
// default separation::kVocalModel).

#include "audio/audio_file.h"
#include "separation/stem_splitter.h"

#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace sinter;
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

int usage()
{
    std::fprintf(stderr, "usage: sinter_split <song> [--out <dir>] [--seconds N] [--cpu] [--six] [--vocals <model>]\n");
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv)  // wide arguments: song names may be non-ASCII
{
    _setmode(_fileno(stdout), _O_BINARY);  // plain LF line ends: no blank lines in run.log
    if (argc < 2) return usage();
    const fs::path repo = SINTER_SOURCE_DIR;
    fs::path song = argv[1];
    fs::path out;
    double seconds = 0.0;
    bool six = false;
    std::string vocalModel = separation::kVocalModel;
    auto device = separation::DevicePreference::Auto;
    for (int i = 2; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--out" && i + 1 < argc) out = argv[++i];
        else if (arg == L"--seconds" && i + 1 < argc) seconds = std::stod(argv[++i]);
        else if (arg == L"--cpu") device = separation::DevicePreference::CpuOnly;
        else if (arg == L"--six") six = true;
        else if (arg == L"--vocals" && i + 1 < argc) vocalModel = utf8(fs::path(argv[++i]));
        else return usage();
    }
    if (out.empty()) out = repo / "data" / "stems" / song.stem();

    auto decoded = decodeAudioFile(utf8(song));
    if (!decoded.audio) {
        std::fprintf(stderr, "%s\n", decoded.error.c_str());
        return 1;
    }
    AudioData mix = resample(*decoded.audio, 44100.0);
    if (mix.numChannels() == 1) mix.channels.push_back(mix.channels[0]);
    mix.channels.resize(2);
    if (seconds > 0.0)
        for (auto& c : mix.channels) c.resize(std::min(c.size(), static_cast<size_t>(seconds * 44100.0)));
    std::printf("%s: %.1f s\n", utf8(song.filename()).c_str(), mix.durationSeconds());
    std::fflush(stdout);

    int lastStep = -1, lastPercent = -1;
    const auto started = std::chrono::steady_clock::now();
    std::optional<separation::Stems> stems;
    try {
        stems = separation::StemSplitter::split(mix.channels, repo / "models", device, [&](int step, double fraction) {
            const int percent = static_cast<int>(fraction * 100.0);
            if (step != lastStep || percent != lastPercent) {
                const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
                std::printf("  %3d%%  %6.1f s  %s\n", percent, t, separation::StemSplitter::stepName(step).c_str());
                std::fflush(stdout);
                lastStep = step;
                lastPercent = percent;
            }
            return true;
        }, vocalModel);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "split failed: %s\n", e.what());
        return 1;
    }
    if (!stems) return 1;

    std::printf("split on the %s in %.1f s (%.2fx real time)\n", stems->device == separation::Device::Gpu ? "GPU" : "CPU",
                stems->seconds, stems->seconds / mix.durationSeconds());
    std::printf("  inside the networks: RoFormer %.1f s, htdemucs_ft %.1f s\n", stems->roformerSeconds, stems->demucsSeconds);
    if (!stems->gpuError.empty()) std::printf("GPU not used: %s\n", stems->gpuError.c_str());

    std::vector<std::pair<const char*, separation::Planar*>> files = {
        {"vocals", &stems->vocals}, {"drums", &stems->drums}, {"bass", &stems->bass}, {"other", &stems->other}};
    std::optional<separation::SixStems> sixStems;
    if (six) {
        separation::Planar instrumental = mix.channels;
        for (size_t c = 0; c < instrumental.size(); ++c)
            for (size_t i = 0; i < instrumental[c].size(); ++i) instrumental[c][i] -= stems->vocals[c][i];
        int lastSixPercent = -100;
        try {
            sixStems = separation::StemSplitter::splitSix(instrumental, stems->other, repo / "models", device, [&](double fraction) {
                const int percent = static_cast<int>(fraction * 100.0);
                if (percent / 10 != lastSixPercent / 10) {
                    std::printf("  %3d%%  6-stem split\n", percent);
                    std::fflush(stdout);
                    lastSixPercent = percent;
                }
                return true;
            });
        } catch (const std::exception& e) {
            std::fprintf(stderr, "6-stem split failed: %s\n", e.what());
            return 1;
        }
        if (!sixStems) return 1;
        std::printf("6-stem split on the %s in %.1f s (htdemucs_6s %.1f s, the rest sharing out \"other\")\n",
                    sixStems->device == separation::Device::Gpu ? "GPU" : "CPU", sixStems->seconds, sixStems->demucsSeconds);
        files[3].second = &sixStems->other;
        files.push_back({"guitar", &sixStems->guitar});
        files.push_back({"piano", &sixStems->piano});
    }
    for (const auto& [name, planar] : files) {
        AudioData audio;
        audio.sampleRate = 44100.0;
        audio.channels = std::move(*planar);
        const fs::path path = out / (std::string(name) + ".wav");
        const std::string error = writeWavFile(utf8(path), audio);
        if (!error.empty()) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
    }
    std::printf("wrote %s\n", utf8(out).c_str());
    return 0;
}
