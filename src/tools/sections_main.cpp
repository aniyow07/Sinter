// sinter_sections: song -> sections with the C++ SongFormer pipeline, for timing and checks.
//
//   sinter_sections <song>... [--cpu] [--dump <dir>]
//
// Decodes each song, downmixes and resamples it to 24 kHz (as the library does at import), and
// prints its sections with each one's key (drone on the section, as the library does). If
// data/golden/sections/<song name>/sections.txt exists (written by
// tools/export/parity_songformer.py), compares with it: same labels, and how far each boundary
// moved. --dump writes each song's 24 kHz mono input to <dir>/<song name>.f32 (little-endian float).

#include "analysis/key_model.h"
#include "analysis/section_model.h"
#include "audio/audio_file.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <io.h>
#include <string>

using namespace sinter;
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::vector<analysis::Section> readSections(const fs::path& path)
{
    std::ifstream in(path);
    std::vector<analysis::Section> out;
    analysis::Section s;
    while (in >> s.start >> s.end >> s.label) out.push_back(s);
    return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    _setmode(_fileno(stdout), _O_BINARY);  // plain LF line ends: no blank lines in run.log
    const fs::path repo = SINTER_SOURCE_DIR;
    std::vector<fs::path> songs;
    auto device = separation::DevicePreference::Auto;
    fs::path dump;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--cpu") device = separation::DevicePreference::CpuOnly;
        else if (arg == L"--dump" && i + 1 < argc) dump = argv[++i];
        else songs.emplace_back(arg);
    }
    if (songs.empty()) {
        std::fprintf(stderr, "usage: sinter_sections <song>... [--cpu]\n");
        return 2;
    }

    std::unique_ptr<analysis::SectionModel> model;
    try {
        model = std::make_unique<analysis::SectionModel>(repo / "models", device);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "cannot open the section model: %s\n", e.what());
        return 1;
    }
    int failures = 0;
    for (const auto& song : songs) {
        auto decoded = decodeAudioFile(utf8(song));
        if (!decoded.audio) {
            std::fprintf(stderr, "%s\n", decoded.error.c_str());
            ++failures;
            continue;
        }
        const auto started = std::chrono::steady_clock::now();
        const std::vector<float> mono = analysis::sectionInput(decoded.audio->channels, decoded.audio->sampleRate,
                                                               model->config());
        const auto sections = model->find(mono);
        if (!dump.empty()) {
            fs::create_directories(dump);
            std::ofstream out(dump / (song.stem().wstring() + L".f32"), std::ios::binary);
            out.write(reinterpret_cast<const char*>(mono.data()), static_cast<std::streamsize>(mono.size() * sizeof(float)));
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        std::printf("%s: %zu sections in %.1f s\n", utf8(song.filename()).c_str(), sections.size(), seconds);
        analysis::KeyModel keys(repo / "models");
        const AudioData& audio = *decoded.audio;
        for (const auto& s : sections) {
            std::string key;
            if (s.label != "silence" && s.end - s.start >= 4.0) {  // as Library::findSectionKeys
                const auto a = static_cast<size_t>(s.start * audio.sampleRate);
                const auto b = std::min(audio.channels[0].size(), static_cast<size_t>(s.end * audio.sampleRate));
                separation::Planar part;
                for (const auto& c : audio.channels)
                    part.emplace_back(c.begin() + static_cast<ptrdiff_t>(a), c.begin() + static_cast<ptrdiff_t>(b));
                const auto found = keys.detect(part, audio.sampleRate);
                char text[32];
                std::snprintf(text, sizeof text, "%s %.2f", analysis::keyName(found.key).c_str(), found.confidence);
                key = text;
            }
            std::printf("  %7.2f %7.2f  %-10s %s\n", s.start, s.end, s.label.c_str(), key.c_str());
        }

        const fs::path golden = repo / "data" / "golden" / "sections" / song.stem() / "sections.txt";
        if (!fs::exists(golden)) continue;
        const auto want = readSections(golden);
        bool sameLabels = want.size() == sections.size();
        double worst = 0.0;
        for (size_t i = 0; sameLabels && i < want.size(); ++i) {
            sameLabels = want[i].label == sections[i].label;
            worst = std::max(worst, std::abs(want[i].start - sections[i].start));
        }
        std::printf("  vs Python: %s, worst boundary shift %.3f s\n",
                    sameLabels ? "labels same" : "DIFFERENT sections", sameLabels ? worst : 0.0);
        if (!sameLabels) ++failures;
        std::fflush(stdout);
    }
    return failures == 0 ? 0 : 1;
}
