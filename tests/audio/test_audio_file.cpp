#include "audio/audio_file.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>

using namespace sinter;

TEST_CASE("decodeAudioFile reads a stereo WAV with the right rate, length and content")
{
    test::TempFile file("decode_stereo.wav");
    const int rate = 44100, frames = 44100; // 1 second
    test::writeWav16(file.path(), rate, {test::sine(440, rate, frames), test::sine(220, rate, frames, 0.25f)});

    const DecodeResult result = decodeAudioFile(file.utf8());
    REQUIRE_MESSAGE(result.audio != nullptr, result.error);
    CHECK(result.audio->sampleRate == 44100.0);
    CHECK(result.audio->numChannels() == 2);
    CHECK(result.audio->numFrames() == frames);
    CHECK(result.audio->durationSeconds() == doctest::Approx(1.0));

    // 16-bit rounding: within 1/32767 of the original.
    const auto original = test::sine(440, rate, frames);
    float worst = 0.0f;
    for (int i = 0; i < frames; ++i)
        worst = std::max(worst, std::fabs(result.audio->channels[0][static_cast<size_t>(i)] - original[static_cast<size_t>(i)]));
    CHECK(worst < 2.0f / 32767.0f);
}

TEST_CASE("decodeAudioFile reports missing and non-audio files")
{
    CHECK(decodeAudioFile("C:/definitely/not/here.wav").audio == nullptr);
    CHECK_FALSE(decodeAudioFile("C:/definitely/not/here.wav").error.empty());

    test::TempFile junk("junk.wav");
    { std::ofstream(junk.path()) << "this is not audio"; }
    const DecodeResult result = decodeAudioFile(junk.utf8());
    CHECK(result.audio == nullptr);
    CHECK_FALSE(result.error.empty());
}

TEST_CASE("resample 44.1 kHz -> 48 kHz keeps duration, pitch and timing")
{
    const int inRate = 44100, frames = 44100;
    AudioData in;
    in.sampleRate = inRate;
    in.channels = {test::sine(1000, inRate, frames)};

    const AudioData out = resample(in, 48000.0);
    CHECK(out.sampleRate == 48000.0);
    CHECK(out.numChannels() == 1);
    CHECK(out.durationSeconds() == doctest::Approx(1.0).epsilon(0.001));

    // Compare against an ideal 1 kHz sine at 48 kHz, away from the edges.
    // Matching phase proves the converter's delay was compensated.
    const auto ideal = test::sine(1000, 48000, static_cast<int>(out.numFrames()));
    double errorSum = 0.0;
    int count = 0;
    for (std::int64_t i = 1000; i < out.numFrames() - 1000; ++i, ++count)
        errorSum += std::fabs(out.channels[0][static_cast<size_t>(i)] - ideal[static_cast<size_t>(i)]);
    CHECK(errorSum / count < 0.01);
}

TEST_CASE("resample at the same rate is a copy")
{
    AudioData in;
    in.sampleRate = 48000;
    in.channels = {{0.1f, 0.2f, 0.3f}};
    const AudioData out = resample(in, 48000.0);
    CHECK(out.channels == in.channels);
}

// Optional: set SINTER_TEST_AUDIO_FILE to a real song (e.g. an MP3 from data/songs)
// to check decoding of real files. Skipped when the variable is not set.
TEST_CASE("decodeAudioFile reads a real song (optional)")
{
    const char* path = std::getenv("SINTER_TEST_AUDIO_FILE");
    if (path == nullptr || *path == '\0') return;

    const DecodeResult result = decodeAudioFile(path);
    REQUIRE_MESSAGE(result.audio != nullptr, result.error);
    MESSAGE("decoded " << result.audio->numChannels() << " ch, " << result.audio->sampleRate << " Hz, "
                       << result.audio->durationSeconds() << " s");
    CHECK(result.audio->durationSeconds() > 10.0);
    float peakValue = 0.0f;
    for (float v : result.audio->channels[0]) peakValue = std::max(peakValue, std::fabs(v));
    CHECK(peakValue > 0.05f); // real music, not silence
}

TEST_CASE("writeWavFile writes 32-bit float that decodes back exactly")
{
    sinter::test::TempFile file("write_float.wav");
    sinter::AudioData audio;
    audio.sampleRate = 44100.0;
    audio.channels = {{0.0f, 0.25f, -0.5f, 1.5f}, {0.125f, -1.0f, 0.75f, -2.0f}};  // beyond +-1 must survive
    REQUIRE(sinter::writeWavFile(file.utf8(), audio).empty());

    const auto decoded = sinter::decodeAudioFile(file.utf8());
    REQUIRE_MESSAGE(decoded.audio != nullptr, decoded.error);
    CHECK(decoded.audio->sampleRate == 44100.0);
    CHECK(decoded.audio->channels == audio.channels);
}

// Optional timing: decode a file and resample it to 48 kHz. Set SINTER_TEST_TIMING_FILE.
TEST_CASE("decode and resample timing (optional)")
{
    const char* path = std::getenv("SINTER_TEST_TIMING_FILE");
    if (path == nullptr || *path == '\0') return;
    const auto t0 = std::chrono::steady_clock::now();
    const auto decoded = decodeAudioFile(path);
    REQUIRE_MESSAGE(decoded.audio != nullptr, decoded.error);
    const auto t1 = std::chrono::steady_clock::now();
    const auto resampled = resample(*decoded.audio, 48000.0);
    const auto t2 = std::chrono::steady_clock::now();
    MESSAGE(decoded.audio->durationSeconds() << " s of audio: decode "
            << std::chrono::duration<double>(t1 - t0).count() << " s, resample to 48 kHz "
            << std::chrono::duration<double>(t2 - t1).count() << " s");
}
