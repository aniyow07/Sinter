#include "separation/stem_splitter.h"

#include "separation/model_config.h"
#include "separation/wiener_share.h"

#include <chrono>
#include <stdexcept>

namespace sinter::separation {

namespace {

// Share of the total time each part takes (RTX 5050: RoFormer ~1.9 s per 2 s step,
// each htdemucs_ft network ~0.2 s per 5.85 s step).
constexpr double kRoformerShare = 0.85;

template <typename Result>
std::unique_ptr<OnnxModel> openModel(const std::filesystem::path& path, DevicePreference device, Result& stems)
{
    std::string error;
    auto model = OnnxModel::open(path, device, error);
    if (!model) throw std::runtime_error(error);
    stems.device = model->device();
    if (stems.gpuError.empty()) stems.gpuError = model->gpuError();
    return model;
}

// Runs every network of a htdemucs bag on `input` (one at a time) and averages them per source
// by the bag's weights: one Planar per source (an empty one if no network makes it).
// `report(network, fraction 0..1 of the bag)` returns false to stop (then nullopt).
template <typename Result>
std::optional<std::vector<Planar>> runDemucsBag(const Planar& input, const DemucsBagModel& bag, DevicePreference device,
                                                Result& stems, const std::function<bool(int, double)>& report)
{
    const DemucsConfig& config = bag.config;
    const size_t S = config.sources.size();
    std::vector<Planar> sum(S, Planar(input.size(), std::vector<float>(input[0].size(), 0.0f)));
    std::vector<float> weightTotal(S, 0.0f);
    const double share = 1.0 / static_cast<double>(bag.networks.size());
    for (size_t k = 0; k < bag.networks.size(); ++k) {
        const auto& entry = bag.networks[k];
        bool used = false;
        for (float w : entry.weights) used = used || w != 0.0f;
        if (!used) continue;

        auto model = openModel(entry.onnx, device, stems);
        const int64_t mixShape[] = {1, config.channels, config.segmentSamples};
        const int64_t magShape[] = {1, 2 * config.channels, config.bins(), config.frames()};
        const DemucsNetwork network = [&](std::span<const float> chunk, std::span<const float> mag,
                                          std::vector<float>& freqOut, std::vector<float>& timeOut) {
            const TensorView inputs[] = {{mixShape, chunk}, {magShape, mag}};
            const auto t0 = std::chrono::steady_clock::now();
            auto outputs = model->run(inputs);
            stems.demucsSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            freqOut = std::move(outputs.at(0).data);
            timeOut = std::move(outputs.at(1).data);
        };
        const int step = static_cast<int>(k);
        const double base = share * static_cast<double>(k);
        std::vector<Planar> out;
        const bool finished = separateDemucs(input, network, config, out, [&](int done, int total) {
            return report(step, base + share * done / total);
        });
        if (!finished) return std::nullopt;
        for (size_t s = 0; s < S; ++s) {
            const float w = entry.weights[s];
            if (w == 0.0f) continue;
            weightTotal[s] += w;
            for (size_t c = 0; c < input.size(); ++c)
                for (size_t i = 0; i < input[c].size(); ++i) sum[s][c][i] += w * out[s][c][i];
        }
    }
    for (size_t s = 0; s < S; ++s) {
        if (weightTotal[s] == 0.0f) {
            sum[s].clear();
            continue;
        }
        for (auto& channel : sum[s])
            for (float& v : channel) v /= weightTotal[s];
    }
    return sum;
}

// The source called `name` of a bag's output; throws if the bag has none.
Planar takeSource(std::vector<Planar>& out, const DemucsConfig& config, const std::string& name, const std::string& model)
{
    for (size_t s = 0; s < config.sources.size(); ++s)
        if (config.sources[s] == name) {
            if (out[s].empty()) throw std::runtime_error("no network of " + model + " makes the " + name + " stem");
            return std::move(out[s]);
        }
    throw std::runtime_error(model + " has no " + name + " stem");
}

}  // namespace

std::optional<Stems> StemSplitter::split(const Planar& mix, const std::filesystem::path& modelsDir,
                                         DevicePreference device, const std::function<bool(int, double)>& report,
                                         const std::string& vocalModel)
{
    const auto started = std::chrono::steady_clock::now();
    Stems stems;

    // 1. Vocals with the RoFormer.
    const RoformerModel roformer = loadRoformerModel(modelsDir / (vocalModel + ".json"));
    if (static_cast<int>(mix.size()) != roformer.config.channels) throw std::runtime_error("the song must be stereo");
    {
        auto model = openModel(roformer.onnx, device, stems);
        const int64_t shape[] = {1, roformer.config.frames, roformer.config.featureSize()};
        const RoformerNetwork network = [&](std::span<const float> features, std::vector<float>& mask) {
            const TensorView input{shape, features};
            const auto t0 = std::chrono::steady_clock::now();
            auto outputs = model->run(std::span(&input, 1));
            stems.roformerSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            mask = std::move(outputs.at(0).data);
        };
        const int step = 0;
        if (!report(step, 0.0)) return std::nullopt;
        const bool finished = separateRoformer(mix, network, roformer.config, stems.vocals, [&](int done, int total) {
            return report(step, kRoformerShare * done / total);
        });
        if (!finished) return std::nullopt;
    }  // RoFormer leaves GPU memory here

    // 2. htdemucs_ft on the instrumental.
    Planar instrumental = mix;
    for (size_t c = 0; c < mix.size(); ++c)
        for (size_t i = 0; i < mix[c].size(); ++i) instrumental[c][i] -= stems.vocals[c][i];

    const DemucsBagModel bag = loadDemucsBagModel(modelsDir / "htdemucs_ft.json");
    const double share = 1.0 - kRoformerShare;
    auto out = runDemucsBag(instrumental, bag, device, stems, [&](int network, double fraction) {
        return report(network + 1, kRoformerShare + share * fraction);
    });
    if (!out) return std::nullopt;

    // 3. Add htdemucs_ft's leftover voice back to the vocals.
    stems.drums = takeSource(*out, bag.config, "drums", "htdemucs_ft");
    stems.bass = takeSource(*out, bag.config, "bass", "htdemucs_ft");
    stems.other = takeSource(*out, bag.config, "other", "htdemucs_ft");
    const Planar leftover = takeSource(*out, bag.config, "vocals", "htdemucs_ft");
    for (size_t c = 0; c < mix.size(); ++c)
        for (size_t i = 0; i < mix[c].size(); ++i) stems.vocals[c][i] += leftover[c][i];

    stems.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    report(static_cast<int>(bag.networks.size()), 1.0);
    return stems;
}

StemSplitter::StemSplitter(std::filesystem::path modelsDir, DevicePreference device)
    : modelsDir_(std::move(modelsDir)), device_(device)
{
}

StemSplitter::~StemSplitter()
{
    cancel();
    if (thread_.joinable()) thread_.join();
}

std::optional<SixStems> StemSplitter::splitSix(const Planar& instrumental, const Planar& other,
                                               const std::filesystem::path& modelsDir, DevicePreference device,
                                               const std::function<bool(double)>& report)
{
    const auto started = std::chrono::steady_clock::now();
    if (instrumental.empty() || other.size() != instrumental.size() || other[0].size() != instrumental[0].size())
        throw std::runtime_error("splitSix: the instrumental and other stem must have the same shape");
    SixStems stems;
    const DemucsBagModel bag = loadDemucsBagModel(modelsDir / "htdemucs_6s.json");
    if (static_cast<int>(instrumental.size()) != bag.config.channels) throw std::runtime_error("the song must be stereo");
    constexpr double kNetworkShare = 0.9;  // the rest is the Wiener step
    auto out = runDemucsBag(instrumental, bag, device, stems, [&](int, double fraction) {
        return report(kNetworkShare * fraction);
    });
    if (!out) return std::nullopt;
    const Planar estimates[] = {takeSource(*out, bag.config, "other", "htdemucs_6s"),
                                takeSource(*out, bag.config, "guitar", "htdemucs_6s"),
                                takeSource(*out, bag.config, "piano", "htdemucs_6s")};
    out.reset();  // the 6s drums, bass and vocals are not used
    const Planar* pointers[] = {&estimates[0], &estimates[1], &estimates[2]};
    std::vector<Planar> parts;
    const bool finished = wienerShare(other, pointers, parts, [&](int done, int total) {
        return report(kNetworkShare + (1.0 - kNetworkShare) * done / total);
    });
    if (!finished) return std::nullopt;
    stems.other = std::move(parts[0]);
    stems.guitar = std::move(parts[1]);
    stems.piano = std::move(parts[2]);
    stems.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    report(1.0);
    return stems;
}

std::string StemSplitter::stepName(int step)
{
    static const char* names[] = {"vocals (RoFormer)", "drums network (htdemucs_ft)", "bass network (htdemucs_ft)",
                                  "other network (htdemucs_ft)", "vocals network (htdemucs_ft)"};
    return step >= 0 && step < 5 ? names[step] : "step " + std::to_string(step);
}

bool StemSplitter::start(Planar mix)
{
    if (state_.load(std::memory_order_acquire) == State::Running) return false;
    if (thread_.joinable()) thread_.join();
    result_.reset();
    error_.clear();
    cancel_ = false;
    step_ = 0;
    fraction_ = 0.0;
    state_.store(State::Running, std::memory_order_release);
    thread_ = std::thread([this, mix = std::move(mix)]() mutable { run(std::move(mix)); });
    return true;
}

void StemSplitter::cancel() { cancel_ = true; }

StemSplitter::Progress StemSplitter::progress() const
{
    Progress p;
    p.state = state_.load(std::memory_order_acquire);
    p.step = step_.load();
    p.fraction = fraction_.load();
    if (p.state == State::Failed) p.error = error_;
    return p;
}

std::optional<Stems> StemSplitter::takeResult()
{
    if (state_.load(std::memory_order_acquire) != State::Done) return std::nullopt;
    auto stems = std::exchange(result_, std::nullopt);
    state_.store(State::Idle, std::memory_order_release);
    return stems;
}

void StemSplitter::run(Planar mix)
{
    State final = State::Cancelled;
    try {
        result_ = split(mix, modelsDir_, device_, [this](int step, double fraction) {
            step_ = step;
            fraction_ = fraction;
            return !cancel_.load();
        });
        if (result_) final = State::Done;
    } catch (const std::exception& e) {
        error_ = e.what();
        final = State::Failed;
    }
    state_.store(final, std::memory_order_release);
}

}  // namespace sinter::separation
