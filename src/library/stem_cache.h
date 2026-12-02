#pragma once

// The stem cache on disk: cache/stems/<audio hash>/<stem>.flac (16-bit FLAC).
// A stem that would clip is saved quieter and its gain is returned, to be stored in the
// library and applied on playback. Background threads only.

#include "audio/audio_file.h"
#include "library/library_db.h"

#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace sinter::separation {
struct Stems;
struct SixStems;
}

namespace sinter::library {

// The stems every song gets, in this order.
inline constexpr std::array<const char*, 4> kStemTypes{"vocals", "drums", "bass", "other"};

// Which separation produced the stems. Change it when the models or the pipeline change:
// stems made by another version are split again.
inline constexpr const char* kStemModelVersion = "bs_roformer_viperx_ep317+htdemucs_ft/1";

// The opt-in 6-stem split (separation::StemSplitter::splitSix) adds these to the four ...
inline constexpr std::array<const char*, 2> kSixStemTypes{"guitar", "piano"};
// ... and replaces "other" with what is left of it, in other_6s.flac (other.flac stays, so the
// song can go back to 4 stems). Those three stems carry this version; it starts with the 4-stem
// version, so a new 4-stem split makes them outdated too.
inline constexpr const char* kSixStemModelVersion = "bs_roformer_viperx_ep317+htdemucs_ft/1+htdemucs_6s/1 (wiener on other)";
static_assert(std::string_view(kSixStemModelVersion).starts_with(kStemModelVersion));
inline constexpr const char* kSixOtherFile = "other_6s.flac";

// SHA-256 (hex) of the decoded audio: sample rate, channel count and every sample.
// Same audio -> same hash, whatever the file is called or where it is.
std::string hashAudio(const AudioData& audio);

// Folder of one song's stems, relative to the cache folder.
std::filesystem::path stemFolder(const std::string& hash);

// Deletes a song's stem folder in two steps, so a failure never leaves half a song: first it is
// set aside (throws std::runtime_error if a file is in use; nothing has changed then), and only
// after `commit` (which may throw: the folder is put back) it is deleted. A folder that does not
// exist is fine. Throws std::invalid_argument if `hash` is not an audio hash.
void deleteStemFolder(const std::filesystem::path& cacheDir, const std::string& hash, const std::function<void()>& commit);

// Deletes folders an earlier deleteStemFolder() set aside but could not finish deleting.
void sweepDeletedStems(const std::filesystem::path& cacheDir);

// The largest sample value kept as is; louder stems are scaled down to it.
inline constexpr float kStemPeak = 0.999f;

// Writes the four stems of `stems` (44.1 kHz) under cacheDir/stemFolder(hash).
// Consumes the audio in `stems`. Returns their records (relative file, gain, model version).
// Throws std::runtime_error.
std::vector<StemRecord> writeStems(const std::filesystem::path& cacheDir, const std::string& hash,
                                   separation::Stems& stems);

// Writes the 6-stem split's other (as kSixOtherFile), guitar and piano next to the song's 4 stems
// (`folder`: relative to the cache folder, as stemFolder()). Consumes the audio. Returns their
// records (other, guitar, piano) with kSixStemModelVersion. Throws std::runtime_error.
std::vector<StemRecord> writeSixStems(const std::filesystem::path& cacheDir, const std::filesystem::path& folder,
                                      separation::SixStems& stems);

// True if `records` are a song's current stems with their files: the 4 stems in kStemTypes order
// (kStemModelVersion), or the 6-stem set (vocals, drums, bass as before, then other, guitar, piano
// with kSixStemModelVersion).
bool stemsUsable(const std::filesystem::path& cacheDir, const std::vector<StemRecord>& records);

// True if the song's stems are the 6-stem set (it has a guitar stem).
bool hasSixStems(const std::vector<StemRecord>& records);

}  // namespace sinter::library
