#pragma once

// LibraryDb: the song library database (SQLite, cache/library.db). See docs/DESIGN.md, Storage.
// Use from one thread only (the library's import worker); it is not thread safe.
// SQLite stays private to this module: this header does not include it.

#include "analysis/features.h"
#include "library/role.h"

#include <array>
#include <cstdint>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sinter::library {

struct SongRecord {
    std::int64_t id = 0;
    std::string hash;           // SHA-256 of the decoded audio (hex): identifies the song
    std::string path;           // UTF-8 path of the original file where it was last seen
    std::int64_t fileSize = 0;  // with fileTime: recognises a known file without decoding it
    std::int64_t fileTime = 0;
    std::string title;
    double durationSeconds = 0.0;
    std::int64_t addedAt = 0;   // seconds since 1970; set by the first saveSong, kept after that
};

// The role suggested for a stem (library/roles.h) and which version of the rule suggested it.
struct RoleSuggestion {
    Role role = Role::Texture;
    std::string version;
    bool operator==(const RoleSuggestion&) const = default;
};

struct StemRecord {
    std::string type;          // vocals, drums, bass, other
    std::string file;          // relative to the cache folder, e.g. stems/<hash>/vocals.flac
    float gain = 1.0f;         // multiply on playback (stems that would clip are saved quieter)
    std::string modelVersion;  // which separation produced it
    // Integrated loudness (LUFS) as played (file times gain); nullopt until measured,
    // kSilentLoudness if the stem is silent.
    std::optional<double> loudness;
    // Energy in 8 bands every 0.5 s (analysis/features.h); nullopt until measured. Removed with the stem.
    std::optional<analysis::FeatureFrames> features;
    // Its suggested role; nullopt until suggested. Removed with the stem (the user's choice is
    // in Overrides::roles and stays).
    std::optional<RoleSuggestion> suggestedRole;
};

inline constexpr double kSilentLoudness = -200.0;

// Every beat of a song (a tempo map) and which of them are Beat 1.
struct BeatRecord {
    std::vector<double> beats;            // seconds, ascending
    std::vector<std::int32_t> downbeats;  // indices into `beats`
    std::string modelVersion;             // which beat tracker produced it
};

// A song's key and tuning.
struct KeyRecord {
    std::array<float, 24> probabilities{};  // class = tonic * 2 + minor, tonic 0 = C
    std::int32_t key = 0;                   // the most likely class
    float confidence = 0.0f;                // its probability
    double tuningCents = 0.0;               // offset from A440 tuning
    std::string modelVersion;               // which key detector produced it
};

// One section of a song as SongFormer found it, in seconds (snapped to bars when read, so a
// manual Beat 1 fix moves it with the bars).
struct SectionRecord {
    double start = 0.0;
    double end = 0.0;
    std::string label;                // intro, verse, chorus, bridge, inst, outro, silence, pre-chorus
    std::optional<std::int32_t> key;  // the section's key (class 0..23); nullopt until found
    float keyConfidence = 0.0f;
};

// All sections of a song, in order, covering it from 0 to its end.
struct SectionsRecord {
    std::vector<SectionRecord> sections;
    std::string modelVersion;         // which section finder produced them
};

// One section of a hand-edited section list: it starts at `start` seconds (a Beat 1, or 0 for
// the first) and runs to the next one's start, the last to the end of the song.
struct SectionFix {
    double start = 0.0;
    std::string label;
    bool operator==(const SectionFix&) const = default;
};

// A stem type the user gave another role.
struct RoleFix {
    std::string type;
    Role role = Role::Texture;
    bool operator==(const RoleFix&) const = default;
};

// Manual fixes to a song's analysis (see library/overrides.h for how they apply).
// Kept nothrow-movable (no std::map): it travels through the library's SPSC queue.
struct Overrides {
    std::int32_t beatOneShift = 0;    // Beat 1 moved this many beats later (earlier if negative)
    std::int32_t tempoScale = 0;      // +1: twice the beats (x2), -1: half (/2), 0: as detected
    std::optional<std::int32_t> key;  // replaces the detected key (class 0..23)
    std::vector<SectionFix> sections; // replaces the detected sections (empty: as detected)
    std::vector<RoleFix> roles;       // by stem type, sorted: replace the suggested roles

    bool empty() const { return beatOneShift == 0 && tempoScale == 0 && !key && sections.empty() && roles.empty(); }

    // The role the user gave stems of `type`, if any.
    std::optional<Role> role(std::string_view type) const
    {
        const auto it = std::find_if(roles.begin(), roles.end(), [&](const RoleFix& f) { return f.type == type; });
        return it == roles.end() ? std::nullopt : std::optional<Role>(it->role);
    }
    // Gives stems of `type` a role (nullopt: back to the suggestion).
    void setRole(const std::string& type, std::optional<Role> r)
    {
        std::erase_if(roles, [&](const RoleFix& f) { return f.type == type; });
        if (!r) return;
        const auto at = std::find_if(roles.begin(), roles.end(), [&](const RoleFix& f) { return f.type > type; });
        roles.insert(at, RoleFix{type, *r});
    }
    bool operator==(const Overrides&) const = default;
};

class LibraryDb {
public:
    static constexpr int kSchemaVersion = 10;

    // Opens or creates the database and brings its schema up to date. nullptr + error on failure.
    static std::unique_ptr<LibraryDb> open(const std::filesystem::path& file, std::string& error);
    ~LibraryDb();
    LibraryDb(const LibraryDb&) = delete;
    LibraryDb& operator=(const LibraryDb&) = delete;

    int schemaVersion() const;

    std::optional<SongRecord> findByHash(const std::string& hash) const;
    std::optional<SongRecord> findByFile(const std::string& path, std::int64_t size, std::int64_t time) const;
    std::vector<SongRecord> allSongs() const;

    // Inserts the song, or updates the song with the same hash (its new path, size, time,
    // title, duration). Returns its id.
    std::int64_t saveSong(const SongRecord& song);

    // Removes a song and everything stored about it (not its stem files).
    void removeSong(std::int64_t songId);

    // Replaces all stems of a song (with their loudness, features and suggested roles if set).
    void setStems(std::int64_t songId, const std::vector<StemRecord>& stems);
    std::vector<StemRecord> stems(std::int64_t songId) const;
    // Sets one stem's measured loudness (LUFS, or kSilentLoudness).
    void setStemLoudness(std::int64_t songId, const std::string& type, double loudness);
    // Sets one stem's features (replacing older ones); the stem must exist.
    void setStemFeatures(std::int64_t songId, const std::string& type, const analysis::FeatureFrames& features);
    // Sets one stem's suggested role (replacing an older one); the stem must exist.
    void setStemRole(std::int64_t songId, const std::string& type, const RoleSuggestion& role);

    // Replaces a song's beats; nullopt if it has none yet.
    void setBeats(std::int64_t songId, const BeatRecord& beats);
    std::optional<BeatRecord> beats(std::int64_t songId) const;

    // Replaces a song's key; nullopt if it has none yet.
    void setKey(std::int64_t songId, const KeyRecord& key);
    std::optional<KeyRecord> key(std::int64_t songId) const;

    // Replaces a song's sections; nullopt if it has none yet (an empty list counts as found).
    void setSections(std::int64_t songId, const SectionsRecord& sections);
    std::optional<SectionsRecord> sections(std::int64_t songId) const;

    // Replaces a song's manual fixes (empty: removes them). Kept when beats or key are found again.
    void setOverrides(std::int64_t songId, const Overrides& overrides);
    Overrides overrides(std::int64_t songId) const;  // empty if none

    // Throws std::runtime_error on database errors (methods above too).

private:
    struct Impl;
    explicit LibraryDb(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace sinter::library
