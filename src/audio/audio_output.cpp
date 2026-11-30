#include "audio/audio_output.h"

#include "common/realtime_guard.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>

namespace sinter {

namespace {

constexpr double kToneHz = 440.0;
constexpr double kRampSeconds = 0.010; // every gain change is ramped over 10 ms

// Runs on the audio thread. No allocation, locks, logging or OS calls in here.
class ToneCallback final : public juce::AudioIODeviceCallback {
public:
    std::atomic<bool> toneOn{false};
    std::atomic<float> volume{0.2f};
    std::atomic<bool> allocateOnce{false}; // debug: deliberately break the realtime rule

    void audioDeviceAboutToStart(juce::AudioIODevice* device) override
    {
        sampleRate_ = device->getCurrentSampleRate();
        phase_ = 0.0;
        gain_ = 0.0f;
        rampStep_ = static_cast<float>(1.0 / (kRampSeconds * sampleRate_));
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext(const float* const*, int,
                                          float* const* out, int numOut, int numSamples,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
        rt::ScopedRealtime realtime;

        if (rt::kGuardEnabled && allocateOnce.exchange(false, std::memory_order_relaxed)) {
            // Breaks the engine rule on purpose so the guard can be seen working.
            sink_ = new float[64];
        }

        const float target = toneOn.load(std::memory_order_relaxed)
                                 ? volume.load(std::memory_order_relaxed)
                                 : 0.0f;
        const double phaseStep = 2.0 * std::numbers::pi * kToneHz / sampleRate_;

        for (int i = 0; i < numSamples; ++i) {
            // Linear ramp toward the target: a full 0 -> 1 change takes kRampSeconds.
            if (gain_ < target)      gain_ = std::min(gain_ + rampStep_, target);
            else if (gain_ > target) gain_ = std::max(gain_ - rampStep_, target);

            const float sample = gain_ * static_cast<float>(std::sin(phase_));
            phase_ += phaseStep;
            if (phase_ >= 2.0 * std::numbers::pi) phase_ -= 2.0 * std::numbers::pi;

            for (int ch = 0; ch < numOut; ++ch)
                if (out[ch] != nullptr) out[ch][i] = sample;
        }
    }

private:
    float* volatile sink_ = nullptr; // keeps the deliberate allocation from being optimised out
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    float gain_ = 0.0f;
    float rampStep_ = 0.0f;
};

} // namespace

struct AudioOutput::Impl {
    // Starts JUCE's message system on the creating (main) thread. Must outlive the
    // device manager, so it is declared first. Its hidden window's messages are
    // dispatched by the app's normal event loop (SDL pumps Windows messages).
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::AudioDeviceManager deviceManager;
    ToneCallback tone;
    bool open = false;
};

AudioOutput::AudioOutput() : impl_(std::make_unique<Impl>()) {}

AudioOutput::~AudioOutput() { close(); }

std::string AudioOutput::open()
{
    if (impl_->open) return {};

    // Shared-mode WASAPI by default (design doc: "Audio device").
    impl_->deviceManager.setCurrentAudioDeviceType("Windows Audio", true);
    const juce::String error = impl_->deviceManager.initialiseWithDefaultDevices(0, 2);
    if (error.isNotEmpty()) return error.toStdString();
    if (impl_->deviceManager.getCurrentAudioDevice() == nullptr) return "No audio output device found.";

    impl_->deviceManager.addAudioCallback(&impl_->tone);
    impl_->open = true;
    return {};
}

void AudioOutput::close()
{
    if (!impl_->open) return;
    impl_->deviceManager.removeAudioCallback(&impl_->tone);
    impl_->deviceManager.closeAudioDevice();
    impl_->open = false;
}

void AudioOutput::setToneOn(bool on) { impl_->tone.toneOn.store(on, std::memory_order_relaxed); }

void AudioOutput::setVolume(float volume)
{
    impl_->tone.volume.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioOutput::triggerRealtimeGuardTest()
{
    impl_->tone.allocateOnce.store(true, std::memory_order_relaxed);
}

AudioOutput::DeviceInfo AudioOutput::deviceInfo() const
{
    DeviceInfo info;
    auto* device = impl_->deviceManager.getCurrentAudioDevice();
    if (!impl_->open || device == nullptr) return info;

    info.open = true;
    info.type = device->getTypeName().toStdString();
    info.name = device->getName().toStdString();
    info.sampleRate = device->getCurrentSampleRate();
    info.bufferSize = device->getCurrentBufferSizeSamples();
    if (info.sampleRate > 0.0)
        info.outputLatencyMs = 1000.0 * (device->getOutputLatencyInSamples() + info.bufferSize) / info.sampleRate;
    return info;
}

} // namespace sinter
