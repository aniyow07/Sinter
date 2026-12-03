#include "audio/exporter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace sinter {

namespace {

constexpr int kBlock = 512;
constexpr double kFadeInSeconds = 0.001;   // beat 0 may cut into a held note
constexpr double kFadeOutSeconds = 0.010;  // the shortest fade-out
constexpr std::size_t kTitleBytes = 40;
constexpr std::size_t kTitles = 3;

// A title with only what a Windows file name may hold, cut at a whole UTF-8 character.
std::string safeTitle(const std::string& title)
{
    std::string out;
    for (const char c : title) {
        const auto u = static_cast<unsigned char>(c);
        const bool bad = u < 32 || u == 127 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
        out += bad ? ' ' : c;
    }
    if (out.size() > kTitleBytes) {
        std::size_t end = kTitleBytes;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) --end;
        out.resize(end);
    }
    const auto first = out.find_first_not_of(" .");
    if (first == std::string::npos) return {};
    return out.substr(first, out.find_last_not_of(" .") - first + 1);
}

std::filesystem::path fromUtf8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

}  // namespace

std::string exportName(const std::vector<std::string>& titles, int bars)
{
    std::vector<std::string> names;
    for (const auto& title : titles) {
        std::string name = safeTitle(title);
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(std::move(name));
    }
    std::string out;
    for (std::size_t i = 0; i < std::min(names.size(), kTitles); ++i) out += (i ? " + " : "") + names[i];
    if (names.size() > kTitles) out += " + " + std::to_string(names.size() - kTitles) + " more";
    if (out.empty()) out = "Sinter";
    return out + " " + std::to_string(bars) + (bars == 1 ? " bar" : " bars");
}

Exporter::~Exporter()
{
    cancel();
    if (thread_.joinable()) thread_.join();
}

bool Exporter::start(ExportJob job)
{
    {
        std::lock_guard lock(mutex_);
        if (status_.state == State::Running) return false;
    }
    if (thread_.joinable()) thread_.join();
    cancel_.store(false);
    progress_.store(0.0);
    {
        std::lock_guard lock(mutex_);
        status_ = {};
        status_.state = State::Running;
    }
    thread_ = std::thread([this, job = std::move(job)] { run(job); });
    return true;
}

Exporter::Status Exporter::status() const
{
    std::lock_guard lock(mutex_);
    Status s = status_;
    s.progress = progress_.load();
    return s;
}

void Exporter::run(const ExportJob& job)
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);  // playback comes first
#endif
    const auto began = std::chrono::steady_clock::now();
    Status result;
    std::filesystem::path part;  // becomes the real file only when complete
    try {
        std::filesystem::create_directories(job.folder);
        const std::string extension = job.format == AudioFormat::Flac ? ".flac" : ".wav";
        std::filesystem::path file = job.folder / fromUtf8(job.name + extension);
        for (int n = 2; std::filesystem::exists(file); ++n)
            file = job.folder / fromUtf8(job.name + " (" + std::to_string(n) + ")" + extension);
        part = file;
        part += ".part";
        if (render(job, part, result.seconds)) {
            std::filesystem::rename(part, file);
            result.state = State::Done;
            result.file = file;
        } else {
            result.state = State::Cancelled;
        }
    } catch (const std::exception& e) {
        result.state = State::Failed;
        result.error = e.what();
    }
    if (result.state != State::Done && !part.empty()) {
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
    }
    result.tookSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    std::lock_guard lock(mutex_);
    status_ = std::move(result);
}

bool Exporter::render(const ExportJob& job, const std::filesystem::path& part, double& seconds)
{
    if (job.bars < 1 || !(job.sampleRate > 0.0) || !job.load) throw std::invalid_argument("Nothing to export");
    Mixer::Setup setup = job.load();
    if (cancel_.load()) return false;
    const double framesPerBeat = job.sampleRate * 60.0 / setup.masterBpm;
    const double framesPerBar = framesPerBeat * setup.beatsPerBar;

    Mixer mixer;
    mixer.prepare(job.sampleRate, kBlock);
    mixer.setClicks(false);
    mixer.setMatched(job.matched);
    mixer.setDucking(job.ducking);
    for (int s = 0; s < Mixer::kSlots; ++s) {
        mixer.setGain(s, job.gains[static_cast<std::size_t>(s)]);
        mixer.setMute(s, job.mutes[static_cast<std::size_t>(s)]);
        mixer.setDrums(s, job.drums[static_cast<std::size_t>(s)]);
        mixer.setThin(s, job.thin[static_cast<std::size_t>(s)]);
        mixer.setTurn(s, job.turns[static_cast<std::size_t>(s)]);
    }
    mixer.startOffline(std::move(setup));

    auto writer = AudioWriter::create(part, job.format, job.sampleRate);
    if (!writer) throw std::runtime_error("Cannot write to the export folder");

    // The count-in bar is rendered and dropped, with the limiter's delay: frame 0 is beat 0.
    const auto skip = static_cast<std::int64_t>(std::llround(framesPerBar)) + mixer.beatClock().latencyFrames;
    const auto total = static_cast<std::int64_t>(std::llround(framesPerBar * job.bars));
    const double fadeIn = std::max(1.0, kFadeInSeconds * job.sampleRate);
    const double fadeOut = std::clamp(framesPerBar * job.fadeBars, kFadeOutSeconds * job.sampleRate, static_cast<double>(total));
    std::vector<float> left(kBlock), right(kBlock);
    for (std::int64_t at = -skip; at < total; at += kBlock) {
        if (cancel_.load()) return false;
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        float* out[] = {left.data(), right.data()};
        mixer.renderOffline(out, kBlock);
        const int from = static_cast<int>(std::clamp<std::int64_t>(-at, 0, kBlock));
        const int to = static_cast<int>(std::min<std::int64_t>(kBlock, total - at));
        for (int f = from; f < to; ++f) {
            const auto frame = static_cast<double>(at + f);
            const double remaining = static_cast<double>(total - 1) - frame;  // 0 on the last frame
            double gain = std::min(1.0, frame / fadeIn);
            if (remaining < fadeOut) gain *= 0.5 - 0.5 * std::cos(std::numbers::pi * remaining / fadeOut);
            if (gain == 1.0) continue;
            left[static_cast<std::size_t>(f)] *= static_cast<float>(gain);
            right[static_cast<std::size_t>(f)] *= static_cast<float>(gain);
        }
        if (to > from && !writer->write(left.data() + from, right.data() + from, to - from))
            throw std::runtime_error("Write failed (disk full?)");
        progress_.store(std::clamp(static_cast<double>(at + kBlock + skip) / static_cast<double>(total + skip), 0.0, 1.0));
    }
    seconds = static_cast<double>(total) / job.sampleRate;
    return true;
}

}  // namespace sinter
