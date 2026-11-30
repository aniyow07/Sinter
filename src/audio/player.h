#pragma once

// Player: plays one song file. Loads it on a background thread, hands it to the
// audio thread through a lock-free queue, and takes old songs back the same way
// so they are freed off the audio thread.
//
// Threads:
//   main thread  - load(), play(), pause(), stop(), update(), status()
//   loader       - decodes and resamples (started by load())
//   audio thread - render()
//
// Every start, stop and song swap fades over 10 ms (no clicks).

#include "audio/audio_file.h"
#include "audio/realtime_source.h"
#include "common/spsc_queue.h"
#include "dsp/linear_ramp.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <span>
#include <string>
#include <vector>

namespace sinter {

class Player final : public RealtimeSource {
public:
    enum class State { Empty, Loading, Ready, Failed };

    struct Status {
        State state = State::Empty;
        std::string fileName;     // song currently loaded (or being loaded)
        std::string error;        // last load error (empty if the last load worked)
        bool playing = false;
        double positionSeconds = 0.0;
        double durationSeconds = 0.0;
    };

    // A metronome click mixed into a loaded song (to hear where the beats are).
    struct Click {
        double seconds = 0.0;
        bool beatOne = false;  // higher and louder
    };

    Player() = default;
    // Destroy only after the audio device using this source has stopped.
    ~Player() override;

    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // --- main thread ---------------------------------------------------------
    // Starts loading a file (UTF-8 path). Ignored while another load is running.
    // A song that is playing keeps playing until the new one is ready, then
    // the new one takes over.
    // `gain` scales the song (stems saved quieter to avoid clipping are played back at
    // their real level with the gain stored in the library).
    // `addToSong` runs on the loader (not the audio thread) after decoding and resampling, to mix
    // something into the song: clicks (addClicks), a key tone (addKeyTone).
    void load(const std::string& utf8Path, float gain = 1.0f, std::function<void(AudioData&)> addToSong = {});
    void play();
    void pause();
    void stop(); // pause and rewind to the start
    void seek(double seconds); // jump to a point; fades out and back in while playing

    // Call once per UI frame: finishes loads and frees songs the audio thread is done with.
    void update();

    Status status() const;
    bool isLoading() const noexcept { return pending_.valid(); }

    // --- audio thread --------------------------------------------------------
    void prepare(double sampleRate, int maxBlockSize) override;
    void render(float* const* out, int numChannels, int numFrames) noexcept override;

private:
    struct Command {
        enum class Type : std::uint8_t { None, Play, Pause, Stop, Seek, SetSong };
        Type type = Type::None;
        std::int64_t frame = 0;    // Seek: target position
        AudioData* song = nullptr; // SetSong: ownership moves to the audio thread
    };

    void send(Command::Type type, std::int64_t frame = 0);
    void retire(AudioData* song) noexcept; // audio thread
    void flushRetired() noexcept;          // audio thread

    // Cross-thread
    SpscQueue<Command, 64> commands_;      // main -> audio
    SpscQueue<AudioData*, 16> retired_;    // audio -> main (songs to free)
    std::atomic<double> deviceRate_{0.0};
    std::atomic<std::int64_t> positionFrames_{0};
    std::atomic<bool> playing_{false};

    // Main thread only
    std::future<DecodeResult> pending_;
    std::string pendingName_;
    AudioData* songToSend_ = nullptr;      // loaded, waiting for room in the queue
    State state_ = State::Empty;
    std::string fileName_;
    std::string error_;
    double durationSeconds_ = 0.0;

    // Audio thread only
    AudioData* song_ = nullptr;
    AudioData* nextSong_ = nullptr;        // waiting for the fade-out to finish
    std::array<AudioData*, 8> retireBacklog_{};
    int retireBacklogCount_ = 0;
    std::int64_t position_ = 0;
    bool wantPlaying_ = false;
    std::int64_t seekWhenSilent_ = -1;     // -1: no jump pending
    dsp::LinearRamp gain_;
};

// Adds a click (a decaying sine: a long loud beep on Beat 1, a short quiet tick otherwise) at each time to every channel of `audio`.
void addClicks(AudioData& audio, std::span<const Player::Click> clicks);

// Adds a quiet sustained chord (root, third, fifth, as sines around C3-B3) through the whole
// song: `key` is a key class (tonic * 2 + minor), tuned like the song by `tuningCents`.
void addKeyTone(AudioData& audio, int key, double tuningCents);

} // namespace sinter
