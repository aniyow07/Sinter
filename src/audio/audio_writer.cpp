#include "audio/audio_writer.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <ctime>

namespace sinter {

struct AudioWriter::Impl {
    std::unique_ptr<juce::AudioFormatWriter> writer;
};

AudioWriter::AudioWriter(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AudioWriter::~AudioWriter() = default;

std::unique_ptr<AudioWriter> AudioWriter::create(const std::filesystem::path& path, AudioFormat format, double sampleRate)
{
    const juce::File file(juce::String(path.wstring().c_str()));
    file.deleteFile();  // the stream would append
    auto fileStream = std::make_unique<juce::FileOutputStream>(file);
    if (!fileStream->openedOk()) return nullptr;
    std::unique_ptr<juce::OutputStream> stream = std::move(fileStream);

    const bool flac = format == AudioFormat::Flac;
    auto options = juce::AudioFormatWriterOptions{}.withSampleRate(sampleRate).withNumChannels(2);
    options = flac ? options.withBitsPerSample(24)
                   : options.withBitsPerSample(32).withSampleFormat(
                         juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
    juce::WavAudioFormat wav;
    juce::FlacAudioFormat flacFormat;
    juce::AudioFormat& juceFormat = flac ? static_cast<juce::AudioFormat&>(flacFormat) : wav;
    auto impl = std::make_unique<Impl>();
    impl->writer = juceFormat.createWriterFor(stream, options);
    if (!impl->writer) {
        stream.reset();
        file.deleteFile();
        return nullptr;
    }
    return std::unique_ptr<AudioWriter>(new AudioWriter(std::move(impl)));
}

bool AudioWriter::write(const float* left, const float* right, int frames)
{
    const float* channels[] = {left, right};
    return impl_->writer->writeFromFloatArrays(channels, 2, frames);
}

std::string localTimestamp()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[64];
    std::strftime(text, sizeof(text), "%Y-%m-%d %H-%M-%S", &local);
    return text;
}

}  // namespace sinter
