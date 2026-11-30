#pragma once

// LockedPlayer: plays parts (stems) from different songs locked to one master tempo and key,
// with an optional metronome on the master grid. Step 1 test bed for the render-ahead design;
// the 3-slot mixer replaces it (item 7).
//
// Threads:
//   main thread   - start(), stop(), status()
//   render worker - stretches every part (PartRenderer) about 100 ms ahead of playback and
//                   writes the sum into a lock-free ring (started by start())
//   audio thread  - render(): only copies from the ring, with a 10 ms fade on start and stop
//
// Master beat 0 is the first Beat 1 of every part. Playback starts one bar early, so the first
// Beat 1 comes after a bar of count-in clicks.

#include "audio/part_renderer.h"
#include "audio/realtime_source.h"
#include "common/audio_ring.h"
#include "dsp/linear_ramp.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace sinter {

class LockedPlayer final : public RealtimeSource {
public:
    struct Setup {
        std::vector<PartSource> parts;
        double masterBpm = 120.0;
        int beatsPerBar = 4;
        bool clicks = true;
    };
    struct Status {
        bool playing = false;
        double masterBeat = 0.0;  // the beat being heard now
        int underruns = 0;        // audio blocks the worker did not fill in time
    };

    LockedPlayer();
    // Destroy only after the audio device using this source has stopped.
    ~LockedPlayer() override;
    LockedPlayer(const LockedPlayer&) = delete;
    LockedPlayer& operator=(const LockedPlayer&) = delete;

    // --- main thread ---------------------------------------------------------
    // Stops what plays, then starts the parts one bar before master beat 0. Needs prepare()
    // first (the device rate). Building the parts allocates; it runs here, not on the audio thread.
    void start(Setup setup);
    void stop();  // fades out; the worker stops
    Status status() const;

    // --- audio thread --------------------------------------------------------
    void prepare(double sampleRate, int maxBlockSize) override;
    void render(float* const* out, int numChannels, int numFrames) noexcept override;

private:
    struct Clicker {  // metronome on the master grid (worker thread)
        int beatsPerBar = 4;
        double sampleRate = 48000.0;
        int64_t age = -1;  // frames since the click started; -1 = silent
        bool beatOne = false;
        void add(float* left, float* right, int frames, double beatStart, double beatsPerFrame) noexcept;
    };

    void workerLoop();

    AudioRing ring_;
    std::atomic<double> deviceRate_{0.0};
    std::atomic<bool> active_{false};
    std::atomic<uint32_t> generation_{0};    // start() count; the audio thread re-primes on change
    std::atomic<int64_t> startPosition_{0};  // ring position of the first frame of this start
    std::atomic<double> startBeat_{0.0};
    std::atomic<double> beatsPerFrame_{0.0};
    std::atomic<int> underruns_{0};

    // Worker (set up by start() while the worker is stopped)
    std::thread worker_;
    std::atomic<bool> quit_{false};
    std::vector<std::unique_ptr<PartRenderer>> parts_;
    Clicker clicker_;
    bool clicks_ = true;
    double workerBeat_ = 0.0;  // master beat of the next frame the worker renders
    std::vector<float> mixLeft_, mixRight_, partLeft_, partRight_;

    // Audio thread only
    uint32_t seenGeneration_ = 0;
    bool primed_ = false;
    dsp::LinearRamp gain_;
    std::vector<float> readLeft_, readRight_;
};

}  // namespace sinter
