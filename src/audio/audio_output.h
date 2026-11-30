#pragma once

#include <memory>
#include <string>

namespace sinter {

// Opens the default sound output (shared-mode WASAPI) and plays a test tone.
// Create it on the main thread (it starts JUCE's message system there).
// All methods are called from the main thread; the audio thread only reads atomics.
class AudioOutput {
public:
    AudioOutput();
    ~AudioOutput();

    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    // Returns an empty string on success, or the error from the device.
    std::string open();
    void close();

    void setToneOn(bool on);
    void setVolume(float volume); // 0..1, linear

    // Debug aid: makes the next audio callback allocate, which the realtime
    // guard (debug builds) must catch. Does nothing harmful in release builds.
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
