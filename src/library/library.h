#pragma once

// Library: the user's songs and their cached stems, with a background import worker.
//
//   import(path)  ->  worker: known file (path, size, time)?    -> ready, nothing decoded
//                             decode, hash the audio: known song? -> ready (renamed/moved file)
//                             else beats + split -> 16-bit FLAC stems -> SQLite -> ready
//                 a song without current beats (imported before beats existed) gets them
//                 from its file, or from its stems if the file is gone
//
// Threads:
//   UI thread      - import(), update(), songs(), stemPath()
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
}

namespace sinter::library {

struct SongEntry {
    enum class State { Queued, Checking, FindingBeats, Splitting, Ready, Failed };

    std::int64_t ticket = 0;  // identifies this entry in the list
    std::int64_t songId = 0;  // database id once known
    State state = State::Queued;
    std::string path;         // UTF-8 path of the original file
    std::string title;
    double durationSeconds = 0.0;
    double progress = 0.0;    // while Splitting: 0..1
    bool fromCache = false;   // Ready without splitting
    std::string error;        // when Failed
    std::vector<StemRecord> stems;  // when Ready
    std::optional<BeatRecord> beats;  // when Ready (nullopt if beat tracking failed or is off)
    std::string beatError;            // why `beats` is missing
};

class Library {
public:
    // Splits a 44.1 kHz stereo mix; `progress(fraction)` returns false to stop (then nullopt).
    using SplitFunction = std::function<std::optional<separation::Stems>(
        const separation::Planar& mix, const std::function<bool(double)>& progress)>;

    // Song (any rate and channels) -> beats with the current model version; throws on failure.
    using BeatFunction = std::function<BeatRecord(const separation::Planar& channels, double sampleRate)>;

    struct Settings {
        std::filesystem::path cacheDir;  // holds library.db and stems/
        SplitFunction split;
        BeatFunction beats;              // empty: no beat tracking
        std::string beatModelVersion;    // stored beats with another version are found again
    };

    // The real splitter: BS-RoFormer + htdemucs_ft from `modelsDir`, GPU if possible.
    static SplitFunction stemSplitter(std::filesystem::path modelsDir);
    // The real beat tracker: Beat This! from `modelsDir`, GPU if possible (opened on first use).
    static BeatFunction beatTracker(std::filesystem::path modelsDir);
    // Settings with the real splitter and beat tracker.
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
    // Absolute path of one of a song's stem files.
    std::filesystem::path stemPath(const StemRecord& stem) const;
    // True while the worker has queued or running imports.
    bool busy() const;

private:
    struct Request {
        std::int64_t ticket = 0;
        std::string path;
    };
    struct Event {
        SongEntry entry;
    };

    void work();
    void process(LibraryDb* db, const std::string& dbError, const Request& request);
    void send(const SongEntry& entry);
    bool beatsCurrent(const std::optional<BeatRecord>& beats) const;
    // Finds beats if they are missing or outdated, saves them, and puts them in `e`.
    void ensureBeats(LibraryDb& db, SongEntry& e, const AudioData* audio);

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
