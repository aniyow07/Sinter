#include "audio/audio_file.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <climits>
#include <cmath>

namespace sinter {

DecodeResult decodeAudioFile(const std::string& utf8Path)
{
    DecodeResult result;

    const juce::File file(juce::String::fromUTF8(utf8Path.c_str()));
    if (!file.existsAsFile()) {
        result.error = "File not found: " + utf8Path;
        return result;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr) {
        result.error = "Unsupported or damaged audio file: " + utf8Path;
        return result;
    }

    const auto numChannels = static_cast<int>(reader->numChannels);
    const auto numFrames = static_cast<std::int64_t>(reader->lengthInSamples);
    if (numChannels <= 0 || numFrames <= 0 || reader->sampleRate <= 0.0) {
        result.error = "Audio file is empty: " + utf8Path;
        return result;
    }

    auto audio = std::make_unique<AudioData>();
    audio->sampleRate = reader->sampleRate;
    audio->channels.assign(static_cast<size_t>(numChannels), std::vector<float>(static_cast<size_t>(numFrames)));

    // Read in chunks: JUCE takes an int sample count.
    constexpr std::int64_t kChunk = 1 << 20;
    std::vector<float*> dest(static_cast<size_t>(numChannels));
    for (std::int64_t start = 0; start < numFrames; start += kChunk) {
        const auto count = static_cast<int>(std::min(kChunk, numFrames - start));
        for (int c = 0; c < numChannels; ++c) dest[static_cast<size_t>(c)] = audio->channels[static_cast<size_t>(c)].data() + start;
        if (!reader->read(dest.data(), numChannels, start, count)) {
            result.error = "Could not read audio data from: " + utf8Path;
            return result;
        }
    }

    result.audio = std::move(audio);
    return result;
}

namespace {

std::string writeAudioFile(juce::AudioFormat& format, const juce::AudioFormatWriterOptions& options,
                           const std::string& utf8Path, const AudioData& audio)
{
    const juce::File file(juce::String::fromUTF8(utf8Path.c_str()));
    if (audio.numChannels() == 0 || audio.sampleRate <= 0.0) return "Nothing to write: " + utf8Path;
    if (!file.getParentDirectory().createDirectory()) return "Cannot create the folder for: " + utf8Path;
    file.deleteFile();

    auto fileStream = std::make_unique<juce::FileOutputStream>(file);
    if (!fileStream->openedOk()) return "Cannot write: " + utf8Path;
    std::unique_ptr<juce::OutputStream> stream = std::move(fileStream);

    std::unique_ptr<juce::AudioFormatWriter> writer =
        format.createWriterFor(stream, options.withSampleRate(audio.sampleRate).withNumChannels(audio.numChannels()));
    if (writer == nullptr) return "Cannot create a writer for: " + utf8Path;

    std::vector<const float*> src(audio.channels.size());
    constexpr std::int64_t kChunk = 1 << 20;
    for (std::int64_t start = 0; start < audio.numFrames(); start += kChunk) {
        const auto count = static_cast<int>(std::min(kChunk, audio.numFrames() - start));
        for (size_t c = 0; c < src.size(); ++c) src[c] = audio.channels[c].data() + start;
        if (!writer->writeFromFloatArrays(src.data(), audio.numChannels(), count)) return "Write failed: " + utf8Path;
    }
    return {};
}

} // namespace

std::string writeFlacFile(const std::string& utf8Path, const AudioData& audio)
{
    juce::FlacAudioFormat flac;
    return writeAudioFile(flac, juce::AudioFormatWriterOptions{}.withBitsPerSample(16), utf8Path, audio);
}

std::string writeWavFile(const std::string& utf8Path, const AudioData& audio)
{
    juce::WavAudioFormat wav;
    return writeAudioFile(wav,
                          juce::AudioFormatWriterOptions{}.withBitsPerSample(32).withSampleFormat(
                              juce::AudioFormatWriterOptions::SampleFormat::floatingPoint),
                          utf8Path, audio);
}

AudioData resample(const AudioData& in, double targetRate)
{
    if (targetRate <= 0.0 || in.sampleRate == targetRate || in.numFrames() == 0) return in;

    const double ratio = in.sampleRate / targetRate; // input samples per output sample
    const auto inFrames = in.numFrames();
    const auto outFrames = static_cast<std::int64_t>(std::floor(static_cast<double>(inFrames) / ratio));

    // The interpolator delays its output by a fixed number of input samples.
    // Produce that many extra outputs and drop them from the front.
    const auto delay = static_cast<std::int64_t>(
        std::lround(juce::WindowedSincInterpolator::getBaseLatency() / ratio));

    AudioData out;
    out.sampleRate = targetRate;
    out.channels.resize(in.channels.size());

    std::vector<float> temp(static_cast<size_t>(outFrames + delay));
    for (size_t c = 0; c < in.channels.size(); ++c) {
        juce::WindowedSincInterpolator interpolator;
        const float* src = in.channels[c].data();
        std::int64_t consumed = 0;
        std::int64_t produced = 0;
        const auto total = static_cast<std::int64_t>(temp.size());
        constexpr std::int64_t kChunk = 1 << 18;
        while (produced < total) {
            const auto n = static_cast<int>(std::min(kChunk, total - produced));
            const auto available = static_cast<int>(std::clamp<std::int64_t>(inFrames - consumed, 0, INT_MAX));
            consumed += interpolator.process(ratio, src + std::min(consumed, inFrames), temp.data() + produced, n,
                                             available, 0);
            produced += n;
        }
        out.channels[c].assign(temp.begin() + delay, temp.end());
    }
    return out;
}

} // namespace sinter
