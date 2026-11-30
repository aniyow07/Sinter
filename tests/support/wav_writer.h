#pragma once

// Test helpers: write small WAV files and make temp paths, without JUCE.

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

namespace sinter::test {

// A unique path in the system temp folder; the file is deleted when this goes out of scope.
class TempFile {
public:
    explicit TempFile(const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("sinter_test_" + name)) {}
    ~TempFile() { std::error_code ec; std::filesystem::remove(path_, ec); }
    const std::filesystem::path& path() const { return path_; }
    std::string utf8() const { const auto s = path_.u8string(); return std::string(s.begin(), s.end()); }

private:
    std::filesystem::path path_;
};

// A unique empty folder in the system temp folder; deleted with its contents when this goes out of scope.
class TempDir {
public:
    explicit TempDir(const std::string& name)
        : path_(std::filesystem::temp_directory_path() / ("sinter_test_" + name))
    {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path_, ec); }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// Writes 16-bit PCM. `channels` are equal length, values in -1..1.
inline void writeWav16(const std::filesystem::path& path, int sampleRate,
                       const std::vector<std::vector<float>>& channels)
{
    const auto numChannels = static_cast<std::uint16_t>(channels.size());
    const auto frames = static_cast<std::uint32_t>(channels.front().size());
    const std::uint32_t dataBytes = frames * numChannels * 2;

    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };

    f.write("RIFF", 4); u32(36 + dataBytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(numChannels);
    u32(static_cast<std::uint32_t>(sampleRate)); u32(static_cast<std::uint32_t>(sampleRate) * numChannels * 2);
    u16(static_cast<std::uint16_t>(numChannels * 2)); u16(16);
    f.write("data", 4); u32(dataBytes);
    for (std::uint32_t i = 0; i < frames; ++i)
        for (const auto& ch : channels) {
            const float v = std::fmax(-1.0f, std::fmin(1.0f, ch[i]));
            u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(v * 32767.0f))));
        }
}

inline std::vector<float> sine(double hz, int sampleRate, int frames, float amplitude = 0.5f)
{
    std::vector<float> out(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i)
        out[static_cast<size_t>(i)] =
            amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * i / sampleRate));
    return out;
}

} // namespace sinter::test
