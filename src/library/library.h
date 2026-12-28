#pragma once

// Library: the user's songs and their cached stems, with a background import worker.
//
//   import(path)  ->  worker: known file (path, size, time)?    -> ready, nothing decoded
//                             decode, hash the audio: known song? -> ready (renamed/moved file)
//                             else split -> 16-bit FLAC stems -> SQLite -> analyze -> ready
//                 analyze: beats, key and sections, for every song that lacks them or has them from an
//                 older model (also songs imported before they existed), from the song's file,
//                 or from its stems if the file is gone
//                 measure: each stem's loudness and features (analysis/features.h), where missing
//                 or from an older feature version
//                 roles: each stem's suggested role (library/roles.h), where missing or from an
//                 older rule
//   splitInSix(ticket) -> worker: the opt-in 6-stem split of a ready song (separation/stem_splitter.h,
//                 splitSix): the song minus its vocals stem -> htdemucs_6s, which shares the
//                 "other" stem out into other, guitar and piano -> saved, measured, roles suggested
//
// Threads:
//   UI thread      - import(), splitInSix(), update(), songs(), stemPath()
//   import worker  - owns the database and does all the work above
// They talk only through two lock-free SPSC queues and atomics (engine rule).

#include "common/spsc_queue.h"
#include "library/library_db.h"
#include "separation/planar.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace sinter {
struct AudioData;
}
namespace sinter::separation {
struct Stems;
struct SixStems;
}

namespace sinter::library {

// True if the stem has loudness and features of the current version (else the worker measures it).
bool stemMeasured(const StemRecord& stem);

// A section on the song's bar grid (its beats with the manual fixes applied).
struct SongSection {
    int startBar = 0;           // index of its first Beat 1
    int endBar = 0;             // one past its last bar
    double start = 0.0;         // seconds: its first Beat 1 (0 for the first section)
    double end = 0.0;           // seconds: the next section's first Beat 1, or the song's end
    std::string label;
    std::optional<std::int32_t> key;  // nullopt until found
    float keyConfidence = 0.0f;
};

struct SongEntry {
    enum class State { Queued, Checking, Splitting, Analyzing, Ready, Failed };

    std::int64_t ticket = 0;  // identifies this entry in the list
    std::int64_t songId = 0;  // database id once known
    std::string hash;         // SHA-256 of the decoded audio, once known: names the song in projects
    State state = State::Queued;
    std::string path;         // UTF-8 path of the original file
    std::string title;
    double durationSeconds = 0.0;
    std::int64_t addedAt = 0;  // seconds since 1970, once saved
    double progress = 0.0;    // while Splitting (or splittingSix): 0..1
    bool fromCache = false;   // Ready without splitting
    std::string error;        // when Failed
    std::vector<StemRecord> stems;  // when Ready: vocals, drums, bass, other (+ guitar, piano when split in 6)
    bool splittingSix = false;      // a "split in 6" is queued or running (the song stays Ready; see progress)
    bool removing = false;          // remove() was asked: leaves the list when it is done
    std::string removeError;        // why the last remove() failed (nothing was deleted)
    std::string sixError;           // why the last "split in 6" failed (the song stays in 4 stems)
    std::vector<Role> roles;        // one per stem: its role with the user's choice applied
    std::optional<BeatRecord> beats;  // when Ready (nullopt if beat tracking failed or is off)
    std::string beatError;            // why `beats` is missing
    std::optional<KeyRecord> key;     // when Ready (nullopt if key detection failed or is off)
    std::string keyError;             // why `key` is missing
    std::vector<SongSection> sections;  // when Ready: on the bar grid of `beats` (empty if none)
    std::string sectionError;           // why `sections` is missing
    // `beats`, `key` and `sections` above have the manual fixes applied; these are what the
    // analysis found.
    Overrides overrides;
    std::optional<BeatRecord> detectedBeats;
    std::optional<KeyRecord> detectedKey;
    std::optional<SectionsRecord> detectedSections;
};

class Library {
public:
    // Splits a 44.1 kHz stereo mix; `progress(fraction)` returns false to stop (then nullopt).
    using SplitFunction = std::function<std::optional<separation::Stems>(
        const separation::Planar& mix, const std::function<bool(double)>& progress)>;

    // The 6-stem split: the song minus its vocals and its "other" stem (44.1 kHz stereo, same
    // length) -> other, guitar and piano adding up to that "other"; nullopt if stopped.
    using SixSplitFunction = std::function<std::optional<separation::SixStems>(
        const separation::Planar& instrumental, const separation::Planar& other, const std::function<bool(double)>& progress)>;

    // Song (any rate and channels) -> beats with the current model version; throws on failure.
    using BeatFunction = std::function<BeatRecord(const separation::Planar& channels, double sampleRate)>;

    // Song (any rate and channels) -> key; throws on failure.
    using KeyFunction = std::function<KeyRecord(const separation::Planar& channels, double sampleRate)>;

    // Song (any rate and channels) -> sections in seconds; throws on failure.
    using SectionFunction = std::function<std::vector<SectionRecord>(const separation::Planar& channels, double sampleRate)>;

    struct Settings {
        std::filesystem::path cacheDir;  // holds library.db and stems/
        SplitFunction split;
        BeatFunction beats;              // empty: no beat tracking
        std::string beatModelVersion;    // stored beats with another version are found again
        KeyFunction key;                 // empty: no key detection
        std::string keyModelVersion;     // stored keys with another version are found again
        SectionFunction sections;        // empty: no section finding
        std::string sectionModelVersion; // stored sections with another version (or another key
                                         // model: section keys) are found again
        SixSplitFunction splitSix;       // empty: no "split in 6"
    };

    // The real splitter: Mel-Band RoFormer + htdemucs_ft from `modelsDir`, GPU if possible.
    static SplitFunction stemSplitter(std::filesystem::path modelsDir);
    // The real 6-stem split: htdemucs_6s from `modelsDir`, GPU if possible.
    static SixSplitFunction sixStemSplitter(std::filesystem::path modelsDir);
    // The real beat tracker: Beat This! from `modelsDir`, GPU if possible (opened on first use).
    static BeatFunction beatTracker(std::filesystem::path modelsDir);
    // The real key detector: drone from `modelsDir` (opened on first use).
    static KeyFunction keyDetector(std::filesystem::path modelsDir);
    // The real section finder: SongFormer from `modelsDir`, GPU if possible. Opened for each song
    // and closed after it (4.3 GB of GPU memory while it runs).
    static SectionFunction sectionFinder(std::filesystem::path modelsDir);
    // Settings with the real splitter, beat tracker, key detector and section finder.
    // Everything above; no section finding when its models (optional) are not in `modelsDir`.
    static Settings defaultSettings(std::filesystem::path cacheDir, const std::filesystem::path& modelsDir);
    // Where the cache lives for the user: %LOCALAPPDATA%\Sinter.
    static std::filesystem::path defaultCacheDir();

    explicit Library(Settings settings);  // starts the worker; it loads the saved songs
    ~Library();                           // stops a running split and waits for the worker

    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    // --- UI thread -------------------------------------------------------------
    // Queues a file for import. Returns false if the queue is full (try again later).
    bool import(const std::string& utf8Path);
    // Applies what the worker reported since the last call. Call once per UI frame.
    void update();
    const std::vector<SongEntry>& songs() const { return songs_; }
    // False when the section models are not there: new songs then get no sections.
    bool findsSections() const { return static_cast<bool>(settings_.sections); }
    // Queues the 6-stem split of a ready 4-stem song (by ticket); it stays Ready and playable
    // meanwhile, with splittingSix set.
    // False if the song cannot be split in 6 (see canSplitInSix) or the queue is full.
    bool splitInSix(std::int64_t ticket);
    bool canSplitInSix(const SongEntry& song) const;
    // Deletes a song from the library (by ticket): its stems, analysis and manual fixes. The
    // original file is never touched. Runs in the background, after what is queued before it.
    // False if it cannot be removed now (see canRemove) or the queue is full.
    bool remove(std::int64_t ticket);
    bool canRemove(const SongEntry& song) const;  // not while it is being imported or split
    // Sets a song's manual fixes (by ticket): applied to its entry at once, saved in the background.
    void setOverrides(std::int64_t ticket, const Overrides& overrides);
    // Absolute path of one of a song's stem files.
    std::filesystem::path stemPath(const StemRecord& stem) const;
    // True while the worker has queued or running imports.
    bool busy() const;

private:
    struct Request {
        std::int64_t ticket = 0;
        std::string path;                    // import this file, or:
        std::int64_t songId = 0;             // save these fixes for this song
        std::optional<Overrides> overrides;
        bool splitSix = false;               // split this song (songId) in 6
        bool remove = false;                 // delete this song (songId)
    };
    struct Event {
        SongEntry entry;
        bool removed = false;     // the song is gone, or:
        std::string removeError;  // it could not be deleted
    };

    void work();
    void process(LibraryDb* db, const std::string& dbError, const Request& request);
    void processSix(LibraryDb& db, const Request& request);
    void processRemove(LibraryDb* db, const std::string& dbError, const Request& request);
    void send(const SongEntry& entry);
    void send(Event event);
    bool beatsCurrent(const std::optional<BeatRecord>& beats) const;
    bool keyCurrent(const std::optional<KeyRecord>& key) const;
    std::string sectionsVersion() const;
    bool sectionsCurrent(const std::optional<SectionsRecord>& sections) const;
    // Each section's key (the key detector on its audio); silence and parts under
    // kShortestKeyedSection seconds are left without one.
    void findSectionKeys(std::vector<SectionRecord>& sections, const AudioData& audio) const;
    static constexpr double kShortestKeyedSection = 4.0;
    // Loads the stored beats, key and sections into `e`; true if all are current (or turned off).
    bool loadAnalysis(const LibraryDb& db, SongEntry& e) const;
    // Finds beats and key where they are missing or outdated, saves them, and puts them in `e`.
    // `audio`: the decoded song, or nullptr to decode it only if something is missing.
    void ensureAnalysis(LibraryDb& db, SongEntry& e, const AudioData* audio);
    // Measures and saves the loudness and features of every stem of `e` that lacks them (or has
    // features of an older version); each stem file is decoded once for both.
    void ensureStemMeasures(LibraryDb& db, SongEntry& e);
    // Suggests and saves the roles of `e`'s stems where they lack one from the current rule
    // (after ensureStemMeasures: the rule reads the features).
    void ensureStemRoles(LibraryDb& db, SongEntry& e);

    Settings settings_;

    // UI -> worker, worker -> UI
    SpscQueue<Request, 256> requests_;
    SpscQueue<Event, 256> events_;
    std::atomic<std::uint32_t> wake_{0};
    std::atomic<bool> stop_{false};
    std::atomic<int> pending_{0};                // imports queued or running
    std::atomic<std::int64_t> progressTicket_{0};  // the import being split, and how far it is
    std::atomic<double> progress_{0.0};

    // UI thread only
    std::vector<SongEntry> songs_;
    std::int64_t nextTicket_ = 1;

    std::thread worker_;  // last: starts after everything above exists
};

}  // namespace sinter::library
