#include "audio/audio_output.h"

#include "audio/realtime_source.h"
#include "common/realtime_guard.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <cstring>

namespace sinter {

namespace {

constexpr int kMaxOutputChannels = 8;

// The audio callback. Runs on the audio thread: no allocation, locks, logging or OS calls.
class MixCallback final : public juce::AudioIODeviceCallback {
public:
    std::array<RealtimeSource*, AudioOutput::kMaxSources> sources{};
    int numSources = 0; // fixed while the device is open
    std::atomic<bool> allocateOnce{false};

    void audioDeviceAboutToStart(juce::AudioIODevice* device) override
    {
        const double rate = device->getCurrentSampleRate();
        const int block = device->getCurrentBufferSizeSamples();
        for (int i = 0; i < numSources; ++i) sources[static_cast<size_t>(i)]->prepare(rate, block);
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext(const float* const*, int,
                                          float* const* out, int numOut, int numSamples,
                                          const juce::AudioIODeviceCallbackContext&) override
    {
        rt::ScopedRealtime realtime;

        if (rt::kGuardEnabled && allocateOnce.exchange(false, std::memory_order_relaxed)) {
            sink_ = new float[64]; // breaks the engine rule on purpose: the guard must stop here
        }

        // Collect the active output channels and clear them; sources add into them.
        std::array<float*, kMaxOutputChannels> channels{};
        int numChannels = 0;
        for (int ch = 0; ch < numOut; ++ch) {
            if (out[ch] == nullptr) continue;
            std::memset(out[ch], 0, sizeof(float) * static_cast<size_t>(numSamples));
            if (numChannels < kMaxOutputChannels) channels[static_cast<size_t>(numChannels++)] = out[ch];
        }

        for (int i = 0; i < numSources; ++i)
            sources[static_cast<size_t>(i)]->render(channels.data(), numChannels, numSamples);
    }

private:
    float* volatile sink_ = nullptr; // keeps the deliberate allocation from being optimised out
};

} // namespace

struct AudioOutput::Impl {
    // Starts JUCE's message system on the creating (main) thread. Declared first so
    // it outlives the device manager. Its messages are dispatched by the app's
    // normal event loop (SDL pumps Windows messages on the main thread).
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::AudioDeviceManager deviceManager;
    MixCallback mix;
    bool open = false;
};

AudioOutput::AudioOutput() : impl_(std::make_unique<Impl>()) {}

AudioOutput::~AudioOutput() { close(); }

bool AudioOutput::addSource(RealtimeSource& source)
{
    if (impl_->open || impl_->mix.numSources >= kMaxSources) return false;
    impl_->mix.sources[static_cast<size_t>(impl_->mix.numSources++)] = &source;
    return true;
}

std::string AudioOutput::open()
{
    if (impl_->open) return {};

    // Shared-mode WASAPI by default (design doc: "Audio device").
    impl_->deviceManager.setCurrentAudioDeviceType("Windows Audio", true);
    const juce::String error = impl_->deviceManager.initialiseWithDefaultDevices(0, 2);
    if (error.isNotEmpty()) return error.toStdString();
    if (impl_->deviceManager.getCurrentAudioDevice() == nullptr) return "No audio output device found.";

    impl_->deviceManager.addAudioCallback(&impl_->mix);
    impl_->open = true;
    return {};
}

void AudioOutput::close()
{
    if (!impl_->open) return;
    impl_->deviceManager.removeAudioCallback(&impl_->mix);
    impl_->deviceManager.closeAudioDevice();
    impl_->open = false;
}

void AudioOutput::triggerRealtimeGuardTest()
{
    impl_->mix.allocateOnce.store(true, std::memory_order_relaxed);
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
