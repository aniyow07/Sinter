#include "separation/model_config.h"

#include <juce_core/juce_core.h>

#include <stdexcept>

namespace sinter::separation {

namespace {

juce::var readJson(const std::filesystem::path& path)
{
    const juce::File file(juce::String(path.wstring().c_str()));
    if (!file.existsAsFile()) throw std::runtime_error("model settings not found: " + path.string());
    juce::var root;
    const auto result = juce::JSON::parse(file.loadFileAsString(), root);
    if (result.failed() || !root.isObject())
        throw std::runtime_error("cannot read " + path.string() + ": " + result.getErrorMessage().toStdString());
    return root;
}

const juce::var& field(const juce::var& object, const char* name, const std::filesystem::path& path)
{
    const juce::var& value = object[name];
    if (value.isVoid()) throw std::runtime_error(path.string() + ": missing \"" + name + "\"");
    return value;
}

int intField(const juce::var& o, const char* name, const std::filesystem::path& p)
{
    return static_cast<int>(field(o, name, p));
}

double doubleField(const juce::var& o, const char* name, const std::filesystem::path& p)
{
    return static_cast<double>(field(o, name, p));
}

std::filesystem::path besideJson(const std::filesystem::path& json, const juce::var& name)
{
    return json.parent_path() / std::filesystem::path(name.toString().toWideCharPointer());
}

}  // namespace

RoformerModel loadRoformerModel(const std::filesystem::path& json)
{
    const juce::var root = readJson(json);
    RoformerModel model;
    RoformerConfig& c = model.config;
    c.sampleRate = intField(root, "sample_rate", json);
    c.channels = intField(root, "channels", json);
    c.nfft = intField(root, "nfft", json);
    c.hop = intField(root, "hop", json);
    c.frames = intField(root, "frames", json);
    c.overlap = intField(root, "overlap", json);
    c.inputPeak = static_cast<float>(doubleField(root, "input_peak", json));
    if (static_cast<bool>(field(root, "stft_normalized", json)))
        throw std::runtime_error(json.string() + ": a normalized STFT is not supported for RoFormer");
    if (intField(root, "chunk_samples", json) != c.chunkSamples())
        throw std::runtime_error(json.string() + ": chunk_samples does not match hop * (frames - 1)");
    model.onnx = besideJson(json, field(root, "onnx", json));
    return model;
}

DemucsBagModel loadDemucsBagModel(const std::filesystem::path& json)
{
    const juce::var root = readJson(json);
    DemucsBagModel model;
    DemucsConfig& c = model.config;
    c.sampleRate = intField(root, "sample_rate", json);
    c.channels = intField(root, "channels", json);
    c.segmentSamples = intField(root, "segment_samples", json);
    c.nfft = intField(root, "nfft", json);
    c.hop = intField(root, "hop", json);
    c.overlap = doubleField(root, "overlap", json);
    c.sources.clear();
    if (const auto* sources = field(root, "sources", json).getArray())
        for (const auto& s : *sources) c.sources.push_back(s.toString().toStdString());
    if (intField(root, "frames", json) != c.frames() || intField(root, "freq_bins", json) != c.bins())
        throw std::runtime_error(json.string() + ": frames/freq_bins do not match the STFT settings");

    const auto* networks = field(root, "networks", json).getArray();
    if (networks == nullptr || networks->isEmpty()) throw std::runtime_error(json.string() + ": no networks");
    for (const auto& n : *networks) {
        DemucsBagModel::Network network;
        network.onnx = besideJson(json, field(n, "onnx", json));
        if (const auto* weights = field(n, "weights", json).getArray())
            for (const auto& w : *weights) network.weights.push_back(static_cast<float>(static_cast<double>(w)));
        if (network.weights.size() != c.sources.size())
            throw std::runtime_error(json.string() + ": each network needs one weight per source");
        model.networks.push_back(std::move(network));
    }
    return model;
}

}  // namespace sinter::separation
