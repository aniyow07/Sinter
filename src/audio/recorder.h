#pragma once

// Recorder: writes what the mixer plays to audio files while it plays ("record what you hear").
//
// Threads:
//   main thread  - start(), stop(), status()
//   audio thread - beginBlock(), pushMix(), pushStem(), endBlock() (the mixer's render())
//   writer       - started by start(): drains the rings and streams them to disk
//
// The audio thread only copies each block into a lock-free ring per file (about 5 s of room);
// the writer thread does all file I/O, so a long jam never builds up in RAM. Every ring is
// read in step, so the mix and the stem files stay sample-aligned. Silence before the first
// sound is left out (the count-in bar, or waiting to press Play), the same frames from every
// file. Frames come only while the mixer plays: stopping the mixer pauses the recording.
//
// Files: "<folder>/Sinter <date> <time>.wav|.flac" for the mix, plus "... slot N.wav" per
// slot when stems are on (N = mixer slot + 1). A slot that stayed silent the whole recording
// (empty, removed, or muted) has its file deleted at stop(), so eight slots do not leave
// eight files behind. The mix is 32-bit float WAV or 24-bit FLAC (it comes after the
// limiter, so it never exceeds -1 dBTP). Stems are always 32-bit float WAV: they come before
// the limiter and may go above full scale.

#include "audio/audio_writer.h"
#include "common/audio_ring.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sinter {

class Recorder {
public:
    using Format = AudioFormat;

    struct Options {
        std::filesystem::path folder;  // created if missing
        Format format = Format::Wav;
        bool stems = false;            // also one file per slot
    };
    struct Status {
        bool recording = false;
        double seconds = 0.0;          // written to the mix file so far
        std::int64_t droppedFrames = 0;  // frames lost because the disk fell behind (should stay 0)
        std::string error;             // last start or write error
        std::vector<std::filesystem::path> lastFiles;  // files of the last finished recording
    };

    // Allocates one ring for the mix and one per stem slot: create before the audio starts.
    explicit Recorder(int stemSlots);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // The user's Music folder + "Sinter".
    static std::filesystem::path defaultFolder();

    // --- main thread ---------------------------------------------------------
    // Opens the files and starts recording at `sampleRate` (the device rate). False on error
    // (see status().error). Ignored while already recording.
    bool start(const Options& options, double sampleRate);
    // Stops, writes what is left and closes the files. Returns them, mix first (empty if
    // nothing was heard: the files are deleted then; silent stem files are always deleted). Safe to call when not recording.
    std::vector<std::filesystem::path> stop();
    Status status() const;
    bool recording() const noexcept { return armed_.load(std::memory_order_acquire); }

    // --- audio thread --------------------------------------------------------
    // Call once per render(), before any push; true if this block should be pushed. Always
    // pair with endBlock(), whatever it returns.
    bool beginBlock() noexcept;
    void endBlock() noexcept;
    void pushMix(const float* left, const float* right, int frames) noexcept;
    bool wantsStems() const noexcept { return stems_.load(std::memory_order_relaxed); }
    void pushStem(int slot, const float* left, const float* right, int frames) noexcept;

private:
    struct Files;  // the open writers (JUCE, kept out of this header)

    void writerLoop();
    bool drain(int maxFrames);  // writer thread; false when nothing was available
    void push(AudioRing& ring, const float* left, const float* right, int frames) noexcept;

    std::vector<std::unique_ptr<AudioRing>> rings_;  // [0] mix, [1 + slot] stems
    std::atomic<bool> armed_{false};
    std::atomic<bool> stems_{false};
    std::atomic<bool> busy_{false};  // the audio thread is between beginBlock() and endBlock()
    std::atomic<std::int64_t> dropped_{0};
    std::atomic<std::int64_t> written_{0};  // frames in the mix file
    std::atomic<double> sampleRate_{0.0};

    // Writer thread
    std::thread writer_;
    std::atomic<bool> finishing_{false};
    std::unique_ptr<Files> files_;
    bool heardSound_ = false;  // leading silence skipped
    std::vector<std::vector<float>> scratch_;  // [ring * 2 + channel]

    mutable std::mutex statusMutex_;  // error_ and lastFiles_ (main + writer, never the audio thread)
    std::string error_;
    std::vector<std::filesystem::path> lastFiles_;
};

}  // namespace sinter
