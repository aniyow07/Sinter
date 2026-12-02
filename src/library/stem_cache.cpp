#include "library/stem_cache.h"

#include "separation/stem_splitter.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace sinter::library {

namespace {

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

juce::MemoryBlock sha256(const void* data, size_t bytes)
{
    return juce::SHA256(data, bytes).getRawData();
}

}  // namespace

std::string hashAudio(const AudioData& audio)
{
    // SHA-256 over a header and the SHA-256 of each channel (JUCE hashes one block at a time;
    // this avoids copying the whole song into one block).
    juce::MemoryBlock all;
    const double rate = audio.sampleRate;
    const auto channels = static_cast<std::int32_t>(audio.channels.size());
    all.append(&rate, sizeof(rate));
    all.append(&channels, sizeof(channels));
    for (const auto& channel : audio.channels) {
        const juce::MemoryBlock digest = sha256(channel.data(), channel.size() * sizeof(float));
        all.append(digest.getData(), digest.getSize());
    }
    return juce::SHA256(all).toHexString().toStdString();
}

std::filesystem::path stemFolder(const std::string& hash)
{
    return std::filesystem::path("stems") / hash;
}

namespace {
constexpr const char* kDeletedSuffix = ".deleted";
}

void deleteStemFolder(const std::filesystem::path& cacheDir, const std::string& hash, const std::function<void()>& commit)
{
    // The hash becomes a folder to delete: accept nothing but a SHA-256.
    const bool isHash = hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos;
    if (!isHash) throw std::invalid_argument("not an audio hash: " + hash);
    const auto folder = cacheDir / stemFolder(hash);
    auto aside = folder;
    aside += kDeletedSuffix;
    std::error_code ec;
    const bool exists = std::filesystem::exists(folder);
    if (exists) {
        std::filesystem::remove_all(aside, ec);  // left over from before
        std::filesystem::rename(folder, aside, ec);
        if (ec) throw std::runtime_error("its stem files are in use (" + ec.message() + ")");
    }
    try {
        commit();
    } catch (...) {
        if (exists) std::filesystem::rename(aside, folder, ec);
        throw;
    }
    std::filesystem::remove_all(aside, ec);  // what fails here goes at the next start
}

void sweepDeletedStems(const std::filesystem::path& cacheDir)
{
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::directory_iterator it(cacheDir / "stems", ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == kDeletedSuffix) found.push_back(it->path());
    for (const auto& path : found) std::filesystem::remove_all(path, ec);
}

namespace {

// One stem as 16-bit FLAC (scaled down with a stored gain if it would clip).
StemRecord writeStem(const std::filesystem::path& cacheDir, const std::filesystem::path& relative, const char* type,
                     const char* version, separation::Planar& channels)
{
    AudioData audio;
    audio.sampleRate = 44100.0;
    audio.channels = std::move(channels);

    float peak = 0.0f;
    for (const auto& channel : audio.channels)
        for (float v : channel) peak = std::max(peak, std::abs(v));
    float gain = 1.0f;
    if (peak > kStemPeak) {
        const float scale = kStemPeak / peak;
        for (auto& channel : audio.channels)
            for (float& v : channel) v *= scale;
        gain = 1.0f / scale;
    }

    const std::string error = writeFlacFile(utf8(cacheDir / relative), audio);
    if (!error.empty()) throw std::runtime_error(error);
    return {type, relative.generic_string(), gain, version};
}

}  // namespace

std::vector<StemRecord> writeStems(const std::filesystem::path& cacheDir, const std::string& hash,
                                   separation::Stems& stems)
{
    separation::Planar* parts[] = {&stems.vocals, &stems.drums, &stems.bass, &stems.other};
    std::vector<StemRecord> records;
    for (size_t i = 0; i < kStemTypes.size(); ++i)
        records.push_back(writeStem(cacheDir, stemFolder(hash) / (std::string(kStemTypes[i]) + ".flac"), kStemTypes[i],
                                    kStemModelVersion, *parts[i]));
    return records;
}

std::vector<StemRecord> writeSixStems(const std::filesystem::path& cacheDir, const std::filesystem::path& folder,
                                      separation::SixStems& stems)
{
    std::vector<StemRecord> records;
    records.push_back(writeStem(cacheDir, folder / kSixOtherFile, "other", kSixStemModelVersion, stems.other));
    records.push_back(writeStem(cacheDir, folder / "guitar.flac", "guitar", kSixStemModelVersion, stems.guitar));
    records.push_back(writeStem(cacheDir, folder / "piano.flac", "piano", kSixStemModelVersion, stems.piano));
    return records;
}

bool hasSixStems(const std::vector<StemRecord>& records)
{
    return std::any_of(records.begin(), records.end(), [](const StemRecord& r) { return r.type == "guitar"; });
}

bool stemsUsable(const std::filesystem::path& cacheDir, const std::vector<StemRecord>& records)
{
    const bool six = records.size() == kStemTypes.size() + kSixStemTypes.size();
    if (records.size() != kStemTypes.size() && !six) return false;
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& r = records[i];
        const char* type = i < kStemTypes.size() ? kStemTypes[i] : kSixStemTypes[i - kStemTypes.size()];
        const bool fromSix = six && i >= kStemTypes.size() - 1;  // other, guitar, piano
        if (r.type != type || r.modelVersion != (fromSix ? kSixStemModelVersion : kStemModelVersion)) return false;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(cacheDir / std::filesystem::path(r.file), ec)) return false;
    }
    return true;
}

}  // namespace sinter::library
