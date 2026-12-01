// SongFormer host code: front-end chunking and window bookkeeping with fake networks, the
// post-processing, bar snapping, and the golden data from tools/export/parity_songformer.py
// (skipped if data/golden/sections or models/songformer_*.onnx are missing).

#include "analysis/section_finder.h"
#include "analysis/section_model.h"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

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

// sections.txt: one "start end label" line per section.
std::vector<Section> readSections(const fs::path& path)
{
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<Section> out;
    Section s;
    while (in >> s.start >> s.end >> s.label) out.push_back(s);
    return out;
}

std::vector<fs::path> goldenSongs()
{
    std::vector<fs::path> songs;
    const fs::path dir = repo() / "data" / "golden" / "sections";
    if (fs::is_directory(dir))
        for (const auto& entry : fs::directory_iterator(dir))
            if (entry.is_directory()) songs.push_back(entry.path());
    return songs;
}

std::string describe(const std::vector<Section>& sections)
{
    std::ostringstream s;
    for (const auto& x : sections) s << x.start << " " << x.label << ", ";
    return s.str();
}

// Stand-in networks: 240 samples per mel frame, 4 mel frames per step, 3 steps per head frame.
// The front end copies the mel frame number (stored in band 0) into each step, so a wrong
// slice shows up as a wrong number.
SectionNetworks fakeNetworks(const SectionConfig& c, std::vector<int>* headSteps)
{
    EncoderNetworks e;
    e.mel = [c](std::span<const float> wave, int& frames) {
        frames = static_cast<int>(wave.size() / 240);
        std::vector<float> mel(static_cast<size_t>(c.melBands) * static_cast<size_t>(frames), 0.0f);
        for (int f = 0; f < frames; ++f) mel[static_cast<size_t>(f)] = static_cast<float>(f);
        return mel;
    };
    e.front = [c](std::span<const float> mel, int frames, int& steps) {
        steps = (frames + c.subsample - 1) / c.subsample;
        std::vector<float> out(static_cast<size_t>(steps) * static_cast<size_t>(c.width), 0.0f);
        for (int s = 0; s < steps; ++s)
            out[static_cast<size_t>(s) * static_cast<size_t>(c.width)] = mel[static_cast<size_t>(s * c.subsample)];
        return out;
    };
    e.encoder = [](std::span<const float> hidden, int) { return std::vector<float>(hidden.begin(), hidden.end()); };
    SectionNetworks n{e, e, {}};
    n.head = [c, headSteps](std::span<const float>, int steps, std::vector<float>& boundary, std::vector<float>& labels) {
        if (headSteps) headSteps->push_back(steps);
        boundary.assign(static_cast<size_t>(steps / 3), -5.0f);
        labels.assign(boundary.size() * c.labels.size(), 0.0f);
    };
    return n;
}

}  // namespace

TEST_CASE("front end in chunks takes each step from the right mel frames")
{
    SectionConfig c;
    c.frontChunk = 100;
    const auto nets = fakeNetworks(c, nullptr);
    for (int frames : {37, 400, 1601, 2003}) {
        std::vector<float> mel(static_cast<size_t>(c.melBands) * static_cast<size_t>(frames), 0.0f);
        for (int f = 0; f < frames; ++f) mel[static_cast<size_t>(f)] = static_cast<float>(f);
        int steps = 0;
        const auto out = frontChunked(nets.muq, mel, frames, c, steps);
        REQUIRE(steps == (frames + 3) / 4);
        bool same = true;
        for (int s = 0; s < steps; ++s)
            same &= out[static_cast<size_t>(s) * static_cast<size_t>(c.width)] == static_cast<float>(4 * s);
        CHECK_MESSAGE(same, frames << " frames");
    }
}

TEST_CASE("song logits: one 420 s window for a short song, two for a long one")
{
    SectionConfig c;
    std::vector<int> windows;
    const auto nets = fakeNetworks(c, &windows);
    std::vector<double> boundary, labels;
    songLogits(std::vector<float>(24000u * 200u, 0.0f), nets, c, boundary, labels);
    CHECK(windows == std::vector<int>{5000});  // 200 s at 25 steps per second
    CHECK(boundary.size() == 5000 / 3);
    CHECK(labels.size() == boundary.size() * c.labels.size());

    windows.clear();
    songLogits(std::vector<float>(24000u * 500u, 0.0f), nets, c, boundary, labels);
    CHECK(windows == std::vector<int>{10500, 2000});  // 420 s, then the last 80 s
    CHECK(boundary.size() == 3500 + 666);
}

TEST_CASE("local maxima keep ties; peak picking keeps the strongest within the window")
{
    const std::vector<double> x{0.1, 0.5, 0.5, 0.2, 0.9, 0.3, 0.0};
    CHECK(localMaxima(x, 3) == std::vector<double>{0.0, 0.5, 0.5, 0.0, 0.9, 0.0, 0.0});

    const std::vector<double> a{0.0, 0.5, 0.0, 0.0, 0.9, 0.0, 0.0};
    const auto p = peakPicking(a, 2, 2);  // 0.9 is 3 frames away: both are peaks
    CHECK(p[1] == doctest::Approx(0.5));
    CHECK(p[4] == doctest::Approx(0.9));
    const auto q = peakPicking(a, 3, 3);  // now 0.9 is within reach of 0.5
    CHECK(q[1] == 0.0);
    CHECK(q[4] == doctest::Approx(0.9 - (0.5 / 3) / 2));
}

TEST_CASE("rules: very short first and last parts join their neighbours")
{
    auto times = [](const std::vector<SectionPoint>& r) {
        std::vector<double> t;
        for (const auto& p : r) t.push_back(p.time);
        return t;
    };
    // a first part under 1 s takes the next part's label
    auto r = ruleCleanup({{0.0, "intro"}, {0.5, "verse"}, {30.0, "chorus"}, {60.0, "end"}});
    CHECK(times(r) == std::vector<double>{0.0, 30.0, 60.0});
    CHECK(r[0].label == "verse");
    // a last part under 1 s is dropped
    r = ruleCleanup({{0.0, "intro"}, {30.0, "verse"}, {59.5, "chorus"}, {60.0, "end"}});
    CHECK(times(r) == std::vector<double>{0.0, 30.0, 60.0});
    // a second part starting by 10 s with the first part's label merges into it
    r = ruleCleanup({{0.0, "verse"}, {8.0, "verse"}, {30.0, "chorus"}, {60.0, "end"}});
    CHECK(times(r) == std::vector<double>{0.0, 30.0, 60.0});
    // a last part of up to 10 s with the label before it merges into that one
    r = ruleCleanup({{0.0, "verse"}, {30.0, "outro"}, {52.0, "outro"}, {60.0, "end"}});
    CHECK(times(r) == std::vector<double>{0.0, 30.0, 60.0});
    // two points are left alone
    r = ruleCleanup({{0.0, "verse"}, {0.5, "end"}});
    CHECK(r.size() == 2);
}

TEST_CASE("sections snap to the nearest Beat 1")
{
    const std::vector<double> bars{0.0, 2.0, 4.0, 6.0, 8.0, 10.0};  // 6 bars, the last runs to the end
    const std::vector<Section> sections{{0.0, 3.1, "intro"}, {3.1, 6.9, "verse"}, {6.9, 12.0, "chorus"}};
    const auto out = snapToBars(sections, bars);
    REQUIRE(out.size() == 3);
    CHECK(out[0].startBar == 0);
    CHECK(out[0].endBar == 2);  // 3.1 s: 4.0 is nearer than 2.0
    CHECK(out[1].startBar == 2);
    CHECK(out[1].endBar == 3);  // 6.9 s: 6.0 is nearer than 8.0
    CHECK(out[2].startBar == 3);
    CHECK(out[2].endBar == 6);
    CHECK(out[2].label == "chorus");

    // a section inside one bar is dropped; the next one starts where it would have
    const std::vector<Section> tiny{{0.0, 4.1, "intro"}, {4.1, 4.6, "verse"}, {4.6, 12.0, "chorus"}};
    const auto t = snapToBars(tiny, bars);
    REQUIRE(t.size() == 2);
    CHECK(t[0].endBar == 2);
    CHECK(t[1].startBar == 2);
    CHECK(t[1].label == "chorus");
    CHECK(t[1].index == 2);

    CHECK(snapToBars(sections, {}).empty());
}

TEST_CASE("golden: sections from the Python logits match")
{
    const auto songs = goldenSongs();
    if (songs.empty()) {
        MESSAGE("skipped: no data/golden/sections (run tools/export/parity_songformer.py)");
        return;
    }
    const SectionConfig c;
    for (const auto& song : songs) {
        const auto b = readF32(song / "boundary_logits.f32");
        const auto f = readF32(song / "label_logits.f32");
        const std::vector<double> boundary(b.begin(), b.end()), labels(f.begin(), f.end());
        const auto got = sectionsFromLogits(boundary, labels, c);
        const auto want = readSections(song / "sections.txt");
        REQUIRE_MESSAGE(got.size() == want.size(), song.filename().string() << ": " << describe(got));
        for (size_t i = 0; i < want.size(); ++i) {
            CHECK(got[i].label == want[i].label);
            CHECK(got[i].start == doctest::Approx(want[i].start).epsilon(1e-9));
            CHECK(got[i].end == doctest::Approx(want[i].end).epsilon(1e-9));
        }
    }
}

TEST_CASE("golden: whole chain with the ONNX networks matches (GPU if possible)")
{
    const auto songs = goldenSongs();
    const fs::path models = repo() / "models";
    if (songs.empty() || !fs::exists(models / "songformer_head.onnx")) {
        MESSAGE("skipped: needs data/golden/sections and models/songformer_*.onnx");
        return;
    }
    SectionModel model(models);
    // One song keeps the test run short; sinter_sections --golden runs every song.
    const fs::path song = songs.front();
    const auto mono = readF32(song / "mono24k.f32");
    std::vector<double> boundary, labels;
    songLogits(mono, model.networks(), model.config(), boundary, labels);
    const auto want = readF32(song / "boundary_logits.f32");
    REQUIRE(boundary.size() == want.size());
    double worst = 0.0;
    for (size_t i = 0; i < want.size(); ++i) worst = std::max(worst, std::abs(boundary[i] - static_cast<double>(want[i])));
    MESSAGE(song.filename().string() << ": boundary logits within " << worst);
    CHECK(worst < 1e-2);

    const auto got = sectionsFromLogits(boundary, labels, model.config());
    const auto wantSections = readSections(song / "sections.txt");
    REQUIRE_MESSAGE(got.size() == wantSections.size(), describe(got));
    for (size_t i = 0; i < got.size(); ++i) {
        CHECK(got[i].label == wantSections[i].label);
        CHECK(std::abs(got[i].start - wantSections[i].start) <= 0.121);
    }
}
