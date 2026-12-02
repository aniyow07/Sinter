#pragma once

// AudioWriter: writes a stereo audio file, block by block. Used by the recorder and the exporter.
// Background threads only. JUCE stays inside the .cpp.

#include <filesystem>
#include <memory>
#include <string>

namespace sinter {

enum class AudioFormat { Wav, Flac };  // 32-bit float WAV, 24-bit FLAC

class AudioWriter {
public:
    // Creates (or replaces) the file. Null on failure, with no file left behind.
    static std::unique_ptr<AudioWriter> create(const std::filesystem::path& path, AudioFormat format, double sampleRate);
    ~AudioWriter();  // finishes the header and closes the file
    AudioWriter(const AudioWriter&) = delete;
    AudioWriter& operator=(const AudioWriter&) = delete;

    bool write(const float* left, const float* right, int frames);  // false: disk full or gone

private:
    struct Impl;
    explicit AudioWriter(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

std::string localTimestamp();  // "2026-12-01 07-30-12": safe in file names, sorts by date

}  // namespace sinter
