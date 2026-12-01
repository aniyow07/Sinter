#pragma once

// Mixer: three slots, each holding one part (a stem from any song) locked to the master
// tempo and key, plus a metronome, through a low-cut and a true-peak limiter.
//
// Threads:
//   main thread   - start(), stop(), swap(), setGain(), setMute(), setClicks(), status()
//   render worker - stretches every slot (PartRenderer) about 100 ms ahead of playback into
//                   one lock-free ring per slot (started by start(), "Pro Audio" priority)
//   audio thread  - render(): reads the same frames from every ring, applies each slot's
//                   fader and mute (ramped over 10 ms), sums, low-cut, limiter; the metronome
//                   is added after the limiter (delayed to match it), so recordings leave it out
//
// Swaps: swap() hands a new part for a slot to the worker, which switches it at the next bar
// line with a 10 ms crossfade that ends exactly on the bar (sample-accurate; the audio thread
// is not involved).
//
// Master beat 0 is the first Beat 1 of every part. Playback starts one bar early, so the first
// Beat 1 comes after a bar of count-in clicks.

#include "audio/part_renderer.h"
#include "audio/realtime_source.h"
#include "audio/recorder.h"
#include "common/audio_ring.h"
#include "common/spsc_queue.h"
#include "dsp/limiter.h"
#include "dsp/linear_ramp.h"
#include "dsp/low_cut.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace sinter {

class Mixer final : public RealtimeSource {
public:
    static constexpr int kSlots = 3;

    struct Setup {
        std::array<std::optional<PartSource>, kSlots> slots;  // empty slots play silence
        double masterBpm = 120.0;
        int beatsPerBar = 4;
    };
    struct Status {
        bool playing = false;
        double masterBeat = 0.0;     // the beat being heard now
        int underruns = 0;           // audio blocks the worker did not fill in time
        float peak = 0.0f;           // output peak since the last status() call (after the limiter)
        float limiterGain = 1.0f;    // smallest limiter gain since the last status() call
    };

    Mixer();
    // Destroy only after the audio device using this source has stopped.
    ~Mixer() override;
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    // --- main thread ---------------------------------------------------------
    // Stops what plays, then starts all slots together one bar before master beat 0. Needs
    // prepare() first (the device rate). Building the parts allocates; it runs here.
    void start(Setup setup);
    void stop();  // fades out; the worker stops
    // Live controls (any time, ramped on the audio thread).
    void setGain(int slot, float gain) noexcept;
    void setMute(int slot, bool muted) noexcept;
    void setClicks(bool on) noexcept;
    void setMasterGain(float gain) noexcept;
    // Loudness matching on (each part's matchGain) or off (raw). Ramped; heard after the
    // ~100 ms the worker renders ahead.
    void setMatched(bool on) noexcept;
    // While playing: replaces a slot's part (nullopt = silence) at the next bar line. Building
    // the part allocates; it runs here. False if not playing or too many swaps are waiting.
    bool swap(int slot, std::optional<PartSource> part);
    // Master beat where a requested swap of `slot` lands; NaN if none is pending.
    double pendingSwapBeat(int slot) const;
    Status status();             // resets the peak and limiter readings
    // Records what the mixer plays (the limited mix without clicks, optionally each slot).
    Recorder& recorder() noexcept { return recorder_; }
    double sampleRate() const noexcept { return deviceRate_.load(); }
    double masterBeat() const;
    bool playing() const { return active_.load(); }   // the beat being heard now

    // --- audio thread --------------------------------------------------------
    void prepare(double sampleRate, int maxBlockSize) override;
    void render(float* const* out, int numChannels, int numFrames) noexcept override;

private:
    static constexpr int kRings = kSlots + 1;  // the last one is the metronome
    static constexpr int kClickRing = kSlots;

    struct Clicker {  // metronome on the master grid (worker thread)
        int beatsPerBar = 4;
        double sampleRate = 48000.0;
        int64_t age = -1;  // frames since the click started; -1 = silent
        bool beatOne = false;
        void add(float* left, float* right, int frames, double beatStart, double beatsPerFrame) noexcept;
    };

    struct SwapRequest {  // main -> worker
        int slot = -1;
        std::unique_ptr<PartRenderer> part;  // null: silence
    };
    struct PendingSwap {  // worker only
        bool active = false;
        bool started = false;  // the new part has been started at its first block
        std::unique_ptr<PartRenderer> part;
        double fadeStart = 0.0;  // master beats; the fade ends on the bar line
    };

    void workerLoop();
    void acceptSwaps(double fadeBeats);
    void renderSlot(int slot, double fadeBeats);
    float trimTarget(const PartRenderer* part) const noexcept;

    std::array<std::unique_ptr<AudioRing>, kRings> rings_;
    std::atomic<double> deviceRate_{0.0};
    std::atomic<bool> active_{false};
    std::atomic<uint32_t> generation_{0};  // start() count; the audio thread re-primes on change
    std::array<std::atomic<int64_t>, kRings> startPositions_{};  // ring positions of this start
    std::atomic<double> startBeat_{0.0};
    std::atomic<double> beatsPerFrame_{0.0};
    std::atomic<int64_t> heardFrames_{0};  // frames played since this start
    std::atomic<int> underruns_{0};
    SpscQueue<SwapRequest, 8> swaps_;
    std::array<std::atomic<double>, kSlots> swapBeats_{};  // worker -> main: pending swap bars
    std::array<std::atomic<float>, kRings> gains_{};
    std::array<std::atomic<bool>, kRings> mutes_{};
    std::atomic<float> masterGain_{1.0f};
    std::atomic<bool> matched_{true};
    std::atomic<float> peak_{0.0f};         // audio -> main, reset by status()
    std::atomic<float> limiterGain_{1.0f};  // audio -> main, reset by status()

    // Worker (set up by start() while the worker is stopped)
    std::thread worker_;
    std::atomic<bool> quit_{false};
    std::array<std::unique_ptr<PartRenderer>, kSlots> parts_;
    Clicker clicker_;
    int beatsPerBar_ = 4;
    double workerBeat_ = 0.0;  // master beat of the next frame the worker renders
    std::array<PendingSwap, kSlots> pending_;
    std::array<float, kSlots> trims_{};  // match gain each slot's part is at now (ramped)
    std::vector<float> workLeft_, workRight_, swapLeft_, swapRight_;

    // Audio thread only
    uint32_t seenGeneration_ = 0;
    bool primed_ = false;
    std::array<dsp::LinearRamp, kRings> slotRamps_;
    dsp::LinearRamp masterRamp_;  // master gain times the start/stop fade
    dsp::LowCut lowCut_;
    dsp::Limiter limiter_;
    std::vector<float> readLeft_, readRight_, busLeft_, busRight_, slotLeft_, slotRight_, masterGains_, clicks_;
    std::vector<float> clickDelay_;  // the metronome, delayed by the limiter's latency
    size_t clickDelayAt_ = 0;

    Recorder recorder_{kSlots};
};

}  // namespace sinter
