#pragma once

// Exporter: saves a mix to a file without playing it, faster than real time.
//
// A low-priority background thread loads the parts, runs them through a private Mixer (the same
// code as live playback, without a sound device or a render worker) and writes the result. The
// file starts on master beat 0 (no count-in, no clicks) and is exactly `bars` long. A cancelled
// or failed export leaves no file behind. Main thread calls everything here.

#include "audio/audio_writer.h"
#include "audio/mixer.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sinter {

struct ExportJob {
    std::function<Mixer::Setup()> load;  // runs on the export thread; may throw
    std::array<float, Mixer::kSlots> gains{};
    std::array<bool, Mixer::kSlots> mutes{};
    std::array<bool, Mixer::kSlots> thin{};
    std::array<dsp::Turn, Mixer::kSlots> turns{};
    bool ducking = false;
    std::array<bool, Mixer::kSlots> drums{};
    bool matched = true;       // loudness matching
    double sampleRate = 48000.0;
    int bars = 16;
    int fadeBars = 0;          // fade-out over the last bars; 0 = only 10 ms against a click
    AudioFormat format = AudioFormat::Wav;
    std::filesystem::path folder;  // created if missing
    std::string name;              // UTF-8, without extension; see exportName()
};

// "Song A + Song B 16 bars": valid in a file name whatever the titles (UTF-8) hold.
std::string exportName(const std::vector<std::string>& titles, int bars);

class Exporter {
public:
    enum class State { Idle, Running, Done, Cancelled, Failed };
    struct Status {
        State state = State::Idle;
        double progress = 0.0;       // 0..1
        double seconds = 0.0;        // length of the finished file
        double tookSeconds = 0.0;    // time the finished export took, loading included
        std::filesystem::path file;  // when Done
        std::string error;           // when Failed
    };

    Exporter() = default;
    ~Exporter();  // cancels
    Exporter(const Exporter&) = delete;
    Exporter& operator=(const Exporter&) = delete;

    bool start(ExportJob job);  // false while one is running
    void cancel() noexcept { cancel_.store(true); }
    Status status() const;

private:
    void run(const ExportJob& job);
    // Writes the audio to `part`; false if cancelled, throws on failure.
    bool render(const ExportJob& job, const std::filesystem::path& part, double& seconds);

    std::thread thread_;
    std::atomic<bool> cancel_{false};
    std::atomic<double> progress_{0.0};
    mutable std::mutex mutex_;
    Status status_;
};

}  // namespace sinter
