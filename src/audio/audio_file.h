#pragma once

// Reading audio files into RAM and converting their sample rate.
// Both are slow and allocate: call them from a background thread only.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sinter {

// Decoded audio: one float vector per channel, all the same length.
struct AudioData {
    double sampleRate = 0.0;
    std::vector<std::vector<float>> channels;

    int numChannels() const noexcept { return static_cast<int>(channels.size()); }
    std::int64_t numFrames() const noexcept
    {
        return channels.empty() ? 0 : static_cast<std::int64_t>(channels.front().size());
    }
    double durationSeconds() const noexcept { return sampleRate > 0.0 ? numFrames() / sampleRate : 0.0; }
};

struct DecodeResult {
    std::unique_ptr<AudioData> audio; // null on failure
    std::string error;                // set on failure
};

// Reads a WAV, FLAC, MP3, Ogg Vorbis or AIFF file. `utf8Path` is UTF-8.
DecodeResult decodeAudioFile(const std::string& utf8Path);

// Writes `audio` as a 32-bit float WAV file (UTF-8 path), replacing any existing file.
// Returns an empty string on success, else the error.
std::string writeWavFile(const std::string& utf8Path, const AudioData& audio);

// Writes `audio` as a 16-bit FLAC file (UTF-8 path), replacing any existing file.
// Samples outside -1..1 are clipped: scale them first. Returns "" on success, else the error.
std::string writeFlacFile(const std::string& utf8Path, const AudioData& audio);

// Returns `in` converted to `targetRate`, same channels, timing preserved
// (the converter's delay is compensated). Returns a copy if the rates match.
// Current converter: JUCE's windowed sinc. Fine for testing; to be replaced
// by a higher quality one in the render-ahead worker.
AudioData resample(const AudioData& in, double targetRate);

} // namespace sinter
