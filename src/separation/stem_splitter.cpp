#include "separation/stem_splitter.h"

#include "separation/model_config.h"

#include <chrono>
#include <stdexcept>

namespace sinter::separation {

namespace {

// Share of the total time each part takes (RTX 5050: RoFormer ~1.9 s per 2 s step,
// each htdemucs_ft network ~0.2 s per 5.85 s step).
constexpr double kRoformerShare = 0.85;

std::unique_ptr<OnnxModel> openModel(const std::filesystem::path& path, DevicePreference device, Stems& stems)
{
    std::string error;
    auto model = OnnxModel::open(path, device, error);
    if (!model) throw std::runtime_error(error);
    stems.device = model->device();
    if (stems.gpuError.empty()) stems.gpuError = model->gpuError();
    return model;
}

}  // namespace

std::optional<Stems> StemSplitter::split(const Planar& mix, const std::filesystem::path& modelsDir,
                                         DevicePreference device, const std::function<bool(int, double)>& report)
{
    const auto started = std::chrono::steady_clock::now();
    Stems stems;

    // 1. Vocals with BS-RoFormer.
    const RoformerModel roformer = loadRoformerModel(modelsDir / "bs_roformer_viperx.json");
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
    const DemucsConfig& config = bag.config;
    const size_t S = config.sources.size();
    std::vector<Planar> sum(S, Planar(mix.size(), std::vector<float>(mix[0].size(), 0.0f)));
    std::vector<float> weightTotal(S, 0.0f);
    const double share = (1.0 - kRoformerShare) / static_cast<double>(bag.networks.size());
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
        const int step = static_cast<int>(k) + 1;
        const double base = kRoformerShare + share * static_cast<double>(k);
        std::vector<Planar> out;
        const bool finished = separateDemucs(instrumental, network, config, out, [&](int done, int total) {
            return report(step, base + share * done / total);
        });
        if (!finished) return std::nullopt;
        for (size_t s = 0; s < S; ++s) {
            const float w = entry.weights[s];
            if (w == 0.0f) continue;
            weightTotal[s] += w;
            for (size_t c = 0; c < mix.size(); ++c)
                for (size_t i = 0; i < mix[c].size(); ++i) sum[s][c][i] += w * out[s][c][i];
        }
    }

    // 3. Average the bag and add htdemucs_ft's leftover voice back to the vocals.
    auto stem = [&](const std::string& name) -> Planar {
        for (size_t s = 0; s < S; ++s)
            if (config.sources[s] == name) {
                if (weightTotal[s] == 0.0f) throw std::runtime_error("no network makes the " + name + " stem");
                Planar p = std::move(sum[s]);
                for (auto& channel : p)
                    for (float& v : channel) v /= weightTotal[s];
                return p;
            }
        throw std::runtime_error("htdemucs_ft has no " + name + " stem");
    };
    stems.drums = stem("drums");
    stems.bass = stem("bass");
    stems.other = stem("other");
    const Planar leftover = stem("vocals");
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

std::string StemSplitter::stepName(int step)
{
    static const char* names[] = {"vocals (BS-RoFormer)", "drums network (htdemucs_ft)", "bass network (htdemucs_ft)",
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
