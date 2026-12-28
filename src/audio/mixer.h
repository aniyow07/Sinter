#pragma once

// Mixer: up to eight slots, each holding one part (a stem from any song) locked to the master
// tempo and key, plus a metronome, through a low-cut and a true-peak limiter.
//
// Slots: kSlots of them always exist, with their rings, faders and ramps made up front, so the
// UI can add and remove slots (grouped by role, see docs/DESIGN.md Features 4) without anything
// being allocated or freed on the audio thread. The mixer does not know about roles. An empty
// slot costs almost nothing: the worker writes silence to its ring without rendering.
//
// Threads:
//   main thread   - start(), stop(), swap(), remove(), setGain(), setMute(), setClicks(), status()
//   render worker - stretches every slot (PartRenderer) about 100 ms ahead of playback into
//                   one lock-free ring per slot (started by start(), "Pro Audio" priority)
//   audio thread  - render(): reads the same frames from every ring, applies each slot's
//                   fader and mute (ramped over 10 ms), sums, hold effects, low-cut, limiter; the metronome
//                   is added after the limiter (delayed to match it), so recordings leave it out
//
// Swaps: swap() hands a new part for a slot to the worker, which switches it at the next bar
// line with a 10 ms crossfade that ends exactly on the bar (sample-accurate; the audio thread
// is not involved). A slot can blend instead (setBlend: vocals): an equal-power crossfade of some
// beats that still ends on the bar, so the new part's pickup comes in under the old one's end.
// remove() empties a slot at once instead: its part fades out over 10 ms from
// the next frame the worker renders (heard about 0.1 s later) and is freed by the worker.
//
// Sections: a part can play one section of its song over and over (PartSource::loop). Each
// slot has a second ("spare") renderer on the same audio; at the end of the section the spare
// starts again at the section's first bar and takes over with the same crossfade. setSection()
// moves a slot to another section (or back to the whole song) at the next phrase line (every
// 4 or 8 bars of the master grid), the same way.
// A whole song starts again the same way, at the bar line after its last sound.
//
// Held changes: while holdChanges(true), swaps, removals and section changes wait. After
// holdChanges(false) the worker takes them all in one pass, so they land on the same bar line
// (removals and section changes too, which otherwise do not wait for a bar / wait for a phrase).
//
// Master beat 0 is the first Beat 1 of every part. Playback starts one bar early, so the first
// Beat 1 comes after a bar of count-in clicks.

#include "audio/beat_clock.h"
#include "audio/part_renderer.h"
#include "audio/realtime_source.h"
#include "audio/recorder.h"
#include "common/audio_clock.h"
#include "common/audio_ring.h"
#include "common/spsc_queue.h"
#include "dsp/dj_filter.h"
#include "dsp/ducker.h"
#include "dsp/echo_out.h"
#include "dsp/hold_effects.h"
#include "dsp/kill_eq.h"
#include "dsp/limiter.h"
#include "dsp/linear_ramp.h"
#include "dsp/low_cut.h"
#include "dsp/slot_shaper.h"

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
    static constexpr int kSlots = 8;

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
    // Without a device or a worker thread (exports): startOffline(), then renderOffline() as fast
    // as the caller likes, on one thread. The audio is what start() and render() would give.
    void startOffline(Setup setup);
    void renderOffline(float* const* out, int numFrames);
    // Live controls (any time, ramped on the audio thread).
    void setGain(int slot, float gain) noexcept;
    void setMute(int slot, bool muted) noexcept;
    // Room between parts that play together (dsp/slot_shaper.h): without its lows; heard in turns.
    void setThin(int slot, bool thin) noexcept;
    void setTurn(int slot, dsp::Turn turn) noexcept;
    // Comes in or goes out over some bars, without changing its part or volume.
    void setMove(int slot, const dsp::Move& move) noexcept;
    void setSwapBars(int bars) noexcept;  // swaps land on lines of this many bars (1); held ones on the next bar
    void setKills(std::uint32_t killed) noexcept;
    // The DJ filter on the whole mix: -1 low-pass .. 0 off .. 1 high-pass (dsp::DjFilter).
    void setDjFilter(float position) noexcept;  // dsp::KillEq bits, on the whole mix
    // Ducking: the slots that are not drums dip when those that are hit.
    void setDucking(bool on) noexcept;
    void setDrums(int slot, bool drums) noexcept;
    // Echo out: when this slot's part is swapped or removed on a bar line, its last half beat
    // echoes away over a bar (dsp::EchoOut) while the new part comes in clean.
    void setEchoOut(int slot, bool on) noexcept;
    // Blend: this slot's swaps and section changes crossfade over this many beats (equal power),
    // ending on the bar line they land on; 0: the quick 10 ms crossfade. Shortened to the time
    // left when asked for less than that before the bar, so a swap never waits an extra bar.
    void setBlend(int slot, double beats) noexcept;
    void setClicks(bool on) noexcept;
    void setMasterGain(float gain) noexcept;
    // Hold-to-play effects on the whole mix (before the limiter), from the next audio block: the
    // ones held now, 0 on release. See dsp/hold_effects.h.
    void setHoldEffects(dsp::HoldEffects::Held held) noexcept;
    void setEffectAmount(dsp::HoldEffects::Kind kind, float amount) noexcept;  // 0 to 1
    void setStutterBeats(double beats) noexcept;  // stutter slice (clamped 1/32..1)
    // Loudness matching on (each part's matchGain) or off (raw). Ramped; heard after the
    // ~100 ms the worker renders ahead.
    void setMatched(bool on) noexcept;
    // While playing: replaces a slot's part (nullopt = silence) at the next bar line. Building
    // the part allocates; it runs here. False if not playing or too many swaps are waiting.
    bool swap(int slot, std::optional<PartSource> part);
    // While playing: empties a slot now (a 10 ms fade from the next frame the worker renders,
    // not at a bar line) and frees its part. A swap still waiting for that slot is dropped.
    // False if not playing or too many requests are waiting.
    bool remove(int slot);
    // Master beat where a requested swap of `slot` lands; NaN if none is pending.
    double pendingSwapBeat(int slot) const;
    // While playing: the slot's part plays `loop` (a section of its song, over and over), or the
    // whole song again (nullopt: the song where it would be had it played, over and over, from the start), from
    // the next phrase line. False if not playing or too many changes are waiting.
    bool setSection(int slot, std::optional<PartSource::SectionLoop> loop);
    // Master beat where a requested section change of `slot` lands; NaN if none is pending.
    double pendingSectionBeat(int slot) const;
    // While playing: true makes every later change (swap, remove, section) wait; false lets all
    // that waited land together on the next bar line. start() turns it off.
    // `landAt` (on release): what waited lands on the first bar line at or after this beat, if
    // that is later than the next one (a scene coming in some bars from now).
    void holdChanges(bool hold, double landAt = 0.0) noexcept;
    int heldChanges() const noexcept { return playing() ? heldCount_.load() : 0; }  // slots waiting
    // Phrase length for section changes: 4 or 8 bars (others are clamped to 1..16).
    void setPhraseBars(int bars) noexcept;
    int phraseBars() const noexcept { return phraseBars_.load(); }
    // How far slot's part is through the section or song it repeats at a master beat, 0 to 1; negative: it
    // plays nothing. For the screen: it may be a block early around a change.
    double sectionProgress(int slot, double masterBeat) const noexcept;
    // Beats until it starts again; -1 if the slot plays nothing.
    double beatsLeft(int slot, double masterBeat) const noexcept;
    // Beats the section or song the slot repeats lasts; 0 if it plays nothing.
    double loopLength(int slot) const noexcept;
    Status status();             // resets the peak and limiter readings
    // Records what the mixer plays (the limited mix without clicks, optionally each slot).
    Recorder& recorder() noexcept { return recorder_; }
    double sampleRate() const noexcept { return deviceRate_.load(); }
    double masterBeat() const;
    // The playback clock, for following the beat being heard between callbacks (the beat lights).
    BeatClock beatClock() const;
    // Each slot's peak level (after its fader and mute, before the limiter) since the last call.
    // One reader only (the meters): reading resets them.
    std::array<float, kSlots> takeSlotLevels() noexcept;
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
        std::unique_ptr<PartRenderer> part;   // null: silence
        std::unique_ptr<PartRenderer> spare;  // the same source, for section loops
        bool now = false;                     // remove(): fade out at once, not at the next bar
        bool held = false;                    // asked for during a hold
        uint32_t order = 0;                   // counts requests, across both queues
    };
    struct SectionRequest {  // main -> worker
        int slot = -1;
        std::optional<PartSource::SectionLoop> loop;
        bool held = false;
        uint32_t order = 0;
    };
    struct SlotChange {  // worker only: the latest requests of a slot, not acted on yet
        std::optional<SwapRequest> swap;
        std::optional<SectionRequest> section;  // asked for after `swap`, if both are set
    };
    struct WantedSection {  // worker only: a section change not scheduled yet
        bool waiting = false;
        bool atBar = false;  // from a hold: lands on the next bar line, not the next phrase line
        double landAt = 0.0;  // from a hold: not before the bar line at or after this beat
        std::optional<PartSource::SectionLoop> loop;
    };
    struct PendingSwap {  // worker only
        enum class Kind { Swap, Section, Wrap };  // new part / another section / loop back to the start
        bool active = false;
        bool started = false;  // the new part has been started at its first block
        Kind kind = Kind::Swap;
        std::unique_ptr<PartRenderer> part;   // Section, Wrap: the slot's spare
        std::unique_ptr<PartRenderer> spare;  // Swap: the new part's spare
        double offset = 0.0;                  // the incoming part's part beat - master beat
        std::optional<PartSource::SectionLoop> loop;  // what the slot loops afterwards
        double fadeStart = 0.0;  // master beats; the fade ends on the bar line
        double fadeBeats = 0.0;  // how long it takes
        bool blend = false;      // equal power (two different sounds), not a straight line
    };

    void begin(Setup setup);  // start(), without the worker
    void workerLoop();
    void renderAhead();       // one block of every slot and the clicks into the rings
    void collectChanges();
    void acceptChanges(double fadeBeats);
    void acceptSwap(SwapRequest request, double fadeBeats, double landAt);
    void acceptSection(const SectionRequest& request, double landAt);
    void scheduleSection(int slot, double fadeBeats);
    double wholeLength(const PartRenderer& part) const;  // beats, whole bars
    double wholeOffset(const PartRenderer* part, double masterBeat) const;
    void renderSlot(int slot);
    // The fade of a change of `slot` landing on `bar` (the quick one, or its blend in the time left).
    void setFade(PendingSwap& pending, int slot, double bar, double fadeBeats) const noexcept;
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
    SpscQueue<SwapRequest, 32> swaps_;  // room for every slot changing at once, twice
    SpscQueue<SectionRequest, 32> sectionRequests_;
    std::array<std::atomic<double>, kSlots> swapBeats_{};     // worker -> main: pending swap bars
    std::array<std::atomic<double>, kSlots> sectionBeats_{};  // worker -> main: pending section changes
    struct SharedLoop {  // worker -> main: the section or song a slot repeats, in master beats; length 0: none
        std::atomic<double> start{0.0};
        std::atomic<double> length{0.0};
    };
    std::array<SharedLoop, kSlots> sharedLoops_;
    std::atomic<int> phraseBars_{4};
    std::atomic<bool> holdChanges_{false};  // main -> worker
    std::atomic<double> landAt_{0.0};       // main -> worker: where released changes land at the earliest
    std::atomic<int> heldCount_{0};         // worker -> main
    uint32_t requestOrder_ = 0;             // main thread only
    std::array<std::atomic<float>, kRings> gains_{};
    std::array<std::atomic<bool>, kRings> mutes_{};
    std::array<std::atomic<bool>, kSlots> thin_{};
    std::array<std::atomic<std::uint32_t>, kSlots> turns_{};  // bars, index and count, 8 bits each
    struct SharedMove {
        std::atomic<int> kind{0};  // Move::Kind, plus 4 for a sweep; stored last
        std::atomic<double> start{0.0}, end{1.0};
    };
    std::array<SharedMove, kSlots> moves_;
    std::atomic<int> swapBars_{1};
    std::atomic<std::uint32_t> kills_{0};
    std::atomic<float> djFilter_{0.0f};
    std::atomic<bool> ducking_{false};
    std::array<std::atomic<bool>, kSlots> drums_{};
    std::array<std::atomic<bool>, kSlots> echoOut_{};  // main -> worker
    std::array<std::atomic<double>, kSlots> blendBeats_{};  // main -> worker
    std::array<dsp::EchoOut, kSlots> echoes_;           // worker only (prepared by begin())
    std::array<int, kSlots> echoFrom_{};                // worker only: where this block's repeats start
    std::atomic<float> masterGain_{1.0f};
    std::atomic<dsp::HoldEffects::Held> holdEffects_{0};
    std::array<std::atomic<float>, dsp::HoldEffects::kCount> effectAmounts_{};
    std::atomic<double> stutterBeats_{0.125};
    std::atomic<bool> matched_{true};
    std::atomic<float> peak_{0.0f};         // audio -> main, reset by status()
    std::atomic<float> limiterGain_{1.0f};  // audio -> main, reset by status()
    std::array<std::atomic<float>, kSlots> slotLevels_{};  // audio -> main, reset by takeSlotLevels()
    AudioClock clock_;                                     // audio -> any: frames heard, when
    std::atomic<uint32_t> clockGeneration_{0};             // the start() the clock belongs to
    std::atomic<int> beatsPerBarShared_{4};
    std::atomic<int> limiterLatency_{0};

    // Worker (set up by start() while the worker is stopped)
    std::thread worker_;
    std::atomic<bool> quit_{false};
    std::array<std::unique_ptr<PartRenderer>, kSlots> parts_;
    std::array<std::unique_ptr<PartRenderer>, kSlots> spares_;  // same source as parts_, idle
    std::array<std::optional<PartSource::SectionLoop>, kSlots> loops_;  // what each slot loops
    std::array<WantedSection, kSlots> wanted_;
    std::array<SlotChange, kSlots> changes_;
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
    std::array<dsp::SlotShaper, kSlots> shapers_;
    dsp::LinearRamp masterRamp_;  // master gain times the start/stop fade
    dsp::LowCut lowCut_;
    dsp::Limiter limiter_;
    dsp::HoldEffects effects_;
    dsp::KillEq killEq_;
    dsp::DjFilter djFilterBus_;
    dsp::Ducker ducker_;
    std::vector<float> duckLeft_, duckRight_, duckGains_;
    std::vector<float> readLeft_, readRight_, busLeft_, busRight_, slotLeft_, slotRight_, masterGains_, clicks_;
    std::vector<float> clickDelay_;  // the metronome, delayed by the limiter's latency
    size_t clickDelayAt_ = 0;

    Recorder recorder_{kSlots};
};

}  // namespace sinter
