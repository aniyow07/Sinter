#pragma once

// The stem cache on disk: cache/stems/<audio hash>/<stem>.flac (16-bit FLAC).
// A stem that would clip is saved quieter and its gain is returned, to be stored in the
// library and applied on playback. Background threads only.

#include "audio/audio_file.h"
#include "library/library_db.h"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace sinter::separation {
struct Stems;
}

namespace sinter::library {

// The stems every song gets, in this order.
inline constexpr std::array<const char*, 4> kStemTypes{"vocals", "drums", "bass", "other"};

// Which separation produced the stems. Change it when the models or the pipeline change:
// stems made by another version are split again.
inline constexpr const char* kStemModelVersion = "bs_roformer_viperx_ep317+htdemucs_ft/1";

// SHA-256 (hex) of the decoded audio: sample rate, channel count and every sample.
// Same audio -> same hash, whatever the file is called or where it is.
std::string hashAudio(const AudioData& audio);

// Folder of one song's stems, relative to the cache folder.
std::filesystem::path stemFolder(const std::string& hash);

// The largest sample value kept as is; louder stems are scaled down to it.
inline constexpr float kStemPeak = 0.999f;

// Writes the four stems of `stems` (44.1 kHz) under cacheDir/stemFolder(hash).
// Consumes the audio in `stems`. Returns their records (relative file, gain, model version).
// Throws std::runtime_error.
std::vector<StemRecord> writeStems(const std::filesystem::path& cacheDir, const std::string& hash,
                                   separation::Stems& stems);

// True if every stem in `records` is the current model version and its file exists.
bool stemsUsable(const std::filesystem::path& cacheDir, const std::vector<StemRecord>& records);

}  // namespace sinter::library
