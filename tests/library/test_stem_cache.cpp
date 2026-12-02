// Stem cache: audio hash, FLAC stems with gain, usability check.

#include "library/stem_cache.h"
#include "separation/stem_splitter.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <cmath>

using namespace sinter;
using namespace sinter::library;

namespace {

AudioData tone(float amplitude, double hz)
{
    AudioData a;
    a.sampleRate = 44100.0;
    a.channels = {test::sine(hz, 44100, 44100, amplitude), test::sine(hz * 1.5, 44100, 44100, amplitude)};
    return a;
}

}  // namespace

TEST_CASE("hashAudio depends on the audio only")
{
    const AudioData a = tone(0.5f, 440.0);
    AudioData b = a;
    CHECK(hashAudio(a) == hashAudio(b));
    CHECK(hashAudio(a).size() == 64);
    b.channels[1][1000] += 1e-6f;
    CHECK(hashAudio(a) != hashAudio(b));
    AudioData c = a;
    c.sampleRate = 48000.0;
    CHECK(hashAudio(a) != hashAudio(c));
}

TEST_CASE("writeStems saves 16-bit FLAC and keeps loud stems unclipped through the gain")
{
    test::TempDir dir("stem_cache");
    separation::Stems stems;
    stems.vocals = tone(1.6f, 440.0).channels;  // would clip
    stems.drums = tone(0.5f, 110.0).channels;
    stems.bass = tone(0.5f, 55.0).channels;
    stems.other = tone(0.5f, 880.0).channels;
    const auto loud = stems.vocals;

    const auto records = writeStems(dir.path(), "abc", stems);
    REQUIRE(records.size() == 4);
    CHECK(records[0].type == "vocals");
    CHECK(records[0].file == "stems/abc/vocals.flac");
    CHECK(records[0].gain == doctest::Approx(1.6f / kStemPeak).epsilon(1e-3));
    CHECK(records[1].gain == 1.0f);
    CHECK(records[0].modelVersion == kStemModelVersion);
    CHECK(stemsUsable(dir.path(), records));

    // Decoded and multiplied by the gain, the loud stem comes back within 16-bit precision.
    const auto decoded = decodeAudioFile((dir.path() / "stems/abc/vocals.flac").string());
    REQUIRE_MESSAGE(decoded.audio != nullptr, decoded.error);
    double worst = 0.0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t i = 0; i < loud[c].size(); ++i)
            worst = std::max(worst, std::abs(static_cast<double>(decoded.audio->channels[c][i]) * records[0].gain - loud[c][i]));
    CHECK(worst < 2.0 * 1.6 / 32767.0);

    auto outdated = records;
    outdated[2].modelVersion = "old";
    CHECK_FALSE(stemsUsable(dir.path(), outdated));
    std::filesystem::remove(dir.path() / "stems/abc/other.flac");
    CHECK_FALSE(stemsUsable(dir.path(), records));
}

TEST_CASE("writeSixStems adds guitar and piano and a new other; stemsUsable knows both sets")
{
    test::TempDir dir("stem_cache_six");
    separation::Stems stems;
    stems.vocals = tone(0.5f, 440.0).channels;
    stems.drums = tone(0.5f, 110.0).channels;
    stems.bass = tone(0.5f, 55.0).channels;
    stems.other = tone(0.5f, 880.0).channels;
    auto records = writeStems(dir.path(), "abc", stems);
    CHECK_FALSE(hasSixStems(records));

    separation::SixStems six;
    six.other = tone(0.2f, 880.0).channels;
    six.guitar = tone(0.2f, 330.0).channels;
    six.piano = tone(0.2f, 660.0).channels;
    const auto added = writeSixStems(dir.path(), "stems/abc", six);
    REQUIRE(added.size() == 3);
    CHECK(added[0].type == "other");
    CHECK(added[0].file == "stems/abc/other_6s.flac");
    CHECK(added[1].file == "stems/abc/guitar.flac");
    CHECK(added[2].file == "stems/abc/piano.flac");
    for (const auto& r : added) CHECK(r.modelVersion == kSixStemModelVersion);
    CHECK(std::filesystem::exists(dir.path() / "stems/abc/other.flac"));  // the 4-stem other stays

    std::vector<StemRecord> all(records.begin(), records.begin() + 3);
    all.insert(all.end(), added.begin(), added.end());
    CHECK(hasSixStems(all));
    CHECK(stemsUsable(dir.path(), all));
    CHECK(stemsUsable(dir.path(), records));  // the 4-stem set still is too

    auto mixed = all;
    mixed[3] = records[3];  // the 4-stem other with guitar and piano: not a set
    CHECK_FALSE(stemsUsable(dir.path(), mixed));
    auto old = all;
    old[4].modelVersion = kStemModelVersion;
    CHECK_FALSE(stemsUsable(dir.path(), old));
    auto swapped = all;
    std::swap(swapped[4], swapped[5]);
    CHECK_FALSE(stemsUsable(dir.path(), swapped));
}
