#pragma once

#include <memory>
#include <string>

namespace sinter {

class RealtimeSource;

// Opens the default sound output (shared-mode WASAPI) and runs the audio
// callback, which mixes every added RealtimeSource into the output.
//
// Create it on the main thread (it starts JUCE's message system there) and call
// every method from the main thread.
class AudioOutput {
public:
    static constexpr int kMaxSources = 8;

    AudioOutput();
    ~AudioOutput(); // closes the device

    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    // Add sources before open(). They must outlive this object (or its close()).
    // Returns false if kMaxSources is reached or the device is already open.
    bool addSource(RealtimeSource& source);

    // Returns an empty string on success, or the error from the device.
    std::string open();
    void close();

    // Debug aid: makes the next audio callback allocate, which the realtime
    // guard (debug builds) must catch. Does nothing in release builds.
    void triggerRealtimeGuardTest();

    struct DeviceInfo {
        bool open = false;
        std::string type;
        std::string name;
        double sampleRate = 0.0;
        int bufferSize = 0;
        double outputLatencyMs = 0.0;
    };
    DeviceInfo deviceInfo() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sinter
