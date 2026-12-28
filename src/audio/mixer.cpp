#include "audio/mixer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <avrt.h>
#endif

namespace sinter {

namespace {

constexpr int kBlock = 512;             // worker render block
constexpr double kAheadSeconds = 0.10;  // how far the worker keeps ahead of playback
constexpr double kFadeSeconds = 0.010;
constexpr int kMaxDeviceBlock = 8192;

// Raises the calling thread to the multimedia scheduler's "Pro Audio" class (Windows), so
// other programs cannot starve the render worker. Undone when the object goes away.
class ProAudioPriority {
public:
    ProAudioPriority()
    {
#ifdef _WIN32
        DWORD task = 0;
        handle_ = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
#endif
    }
    ~ProAudioPriority()
    {
#ifdef _WIN32
        if (handle_) AvRevertMmThreadCharacteristics(handle_);
#endif
    }
    ProAudioPriority(const ProAudioPriority&) = delete;
    ProAudioPriority& operator=(const ProAudioPriority&) = delete;

private:
#ifdef _WIN32
    HANDLE handle_ = nullptr;
#endif
};

}  // namespace

Mixer::Mixer()
{
    for (auto& ring : rings_) ring = std::make_unique<AudioRing>(1 << 15);  // 0.68 s at 48 kHz
    for (auto& g : gains_) g.store(1.0f);
    for (auto& a : effectAmounts_) a.store(1.0f);
    for (auto& m : mutes_) m.store(false);
    for (auto* v : {&workLeft_, &workRight_, &swapLeft_, &swapRight_}) v->resize(kBlock);
    for (auto& b : swapBeats_) b.store(std::nan(""));
    for (auto& b : sectionBeats_) b.store(std::nan(""));
    for (auto* v : {&readLeft_, &readRight_, &busLeft_, &busRight_, &slotLeft_, &slotRight_, &masterGains_, &clicks_, &duckLeft_, &duckRight_, &duckGains_})
        v->resize(kMaxDeviceBlock);
}

Mixer::~Mixer() { stop(); }

void Mixer::start(Setup setup)
{
    begin(std::move(setup));
    worker_ = std::thread([this] { workerLoop(); });
}

void Mixer::startOffline(Setup setup) { begin(std::move(setup)); }

void Mixer::renderOffline(float* const* out, int numFrames)
{
    // Enough for this call, and for render() to see the worker's usual lead before the first sound.
    const auto lead = static_cast<int64_t>(kAheadSeconds * deviceRate_.load());
    while (rings_[kClickRing]->available() < std::max<int64_t>(numFrames, lead)) renderAhead();
    render(out, 2, numFrames);
}

void Mixer::begin(Setup setup)
{
    stop();
    const double rate = deviceRate_.load();
    if (!(rate > 0.0)) throw std::logic_error("Mixer: prepare() first");
    const double beatsPerFrame = setup.masterBpm / 60.0 / rate;
    const double startBeat = -static_cast<double>(setup.beatsPerBar);  // one bar of count-in
    for (int s = 0; s < kSlots; ++s) {
        const auto i = static_cast<size_t>(s);
        auto& slot = setup.slots[i];
        parts_[i].reset();
        spares_[i].reset();
        loops_[i].reset();
        wanted_[i] = {};
        changes_[i] = {};
        echoes_[i].prepare(rate);  // the worker is stopped
        if (!slot) continue;
        const auto source = std::make_shared<const PartSource>(std::move(*slot));
        parts_[i] = std::make_unique<PartRenderer>(source, rate, kBlock);
        spares_[i] = std::make_unique<PartRenderer>(source, rate, kBlock);
        loops_[i] = source->loop;
        // Master beat 0 is the section's first bar (the count-in bar plays the bar before it).
        parts_[i]->start(startBeat, beatsPerFrame, source->loop ? source->loop->start : 0.0);
    }
    for (int s = 0; s < kSlots; ++s) trims_[static_cast<size_t>(s)] = trimTarget(parts_[static_cast<size_t>(s)].get());
    clicker_ = Clicker{setup.beatsPerBar, rate};
    beatsPerBar_ = setup.beatsPerBar;
    beatsPerBarShared_.store(setup.beatsPerBar);
    workerBeat_ = startBeat;
    holdChanges_.store(false);
    landAt_.store(0.0);
    heldCount_.store(0);
    SwapRequest stale;
    while (swaps_.tryPop(stale)) {}  // swaps sent after the last stop are dropped
    SectionRequest staleSection;
    while (sectionRequests_.tryPop(staleSection)) {}
    for (int s = 0; s < kSlots; ++s) {
        pending_[static_cast<size_t>(s)] = {};
        swapBeats_[static_cast<size_t>(s)].store(std::nan(""));
        sectionBeats_[static_cast<size_t>(s)].store(std::nan(""));
    }

    // The worker is stopped and the audio thread only reads, so the write positions are stable.
    for (int r = 0; r < kRings; ++r) startPositions_[static_cast<size_t>(r)].store(rings_[static_cast<size_t>(r)]->writePosition());
    startBeat_.store(startBeat);
    beatsPerFrame_.store(beatsPerFrame);
    heardFrames_.store(0);
    underruns_.store(0);
    generation_.fetch_add(1, std::memory_order_release);
    active_.store(true, std::memory_order_release);
    quit_.store(false);
}

void Mixer::stop()
{
    active_.store(false, std::memory_order_release);
    if (worker_.joinable()) {
        quit_.store(true);
        worker_.join();
    }
}

void Mixer::setGain(int slot, float gain) noexcept
{
    if (slot >= 0 && slot < kSlots) gains_[static_cast<size_t>(slot)].store(std::max(0.0f, gain));
}

void Mixer::setMute(int slot, bool muted) noexcept
{
    if (slot >= 0 && slot < kSlots) mutes_[static_cast<size_t>(slot)].store(muted);
}

void Mixer::setMove(int slot, const dsp::Move& move) noexcept
{
    if (slot < 0 || slot >= kSlots) return;
    auto& shared = moves_[static_cast<size_t>(slot)];
    shared.end.store(move.end);
    shared.start.store(move.start);
    shared.kind.store(static_cast<int>(move.kind) + (move.sweep ? 4 : 0), std::memory_order_release);
}

void Mixer::setSwapBars(int bars) noexcept { swapBars_.store(std::clamp(bars, 1, 16)); }

void Mixer::setKills(std::uint32_t killed) noexcept { kills_.store(killed); }

void Mixer::setDjFilter(float position) noexcept { djFilter_.store(std::clamp(position, -1.0f, 1.0f)); }

void Mixer::setDucking(bool on) noexcept { ducking_.store(on); }

void Mixer::setDrums(int slot, bool drums) noexcept
{
    if (slot >= 0 && slot < kSlots) drums_[static_cast<size_t>(slot)].store(drums);
}

void Mixer::setEchoOut(int slot, bool on) noexcept
{
    if (slot >= 0 && slot < kSlots) echoOut_[static_cast<size_t>(slot)].store(on);
}

void Mixer::setBlend(int slot, double beats) noexcept
{
    if (slot >= 0 && slot < kSlots) blendBeats_[static_cast<size_t>(slot)].store(std::clamp(beats, 0.0, 16.0), std::memory_order_relaxed);
}

void Mixer::setFade(PendingSwap& pending, int slot, double bar, double fadeBeats) const noexcept
{
    const double blend = std::min(blendBeats_[static_cast<size_t>(slot)].load(std::memory_order_relaxed), bar - workerBeat_);
    pending.blend = blend > fadeBeats;
    pending.fadeBeats = pending.blend ? blend : fadeBeats;
    pending.fadeStart = bar - pending.fadeBeats;
}

void Mixer::setThin(int slot, bool thin) noexcept
{
    if (slot >= 0 && slot < kSlots) thin_[static_cast<size_t>(slot)].store(thin);
}

void Mixer::setTurn(int slot, dsp::Turn turn) noexcept
{
    if (slot < 0 || slot >= kSlots) return;
    const auto byte = [](int v) { return static_cast<std::uint32_t>(std::clamp(v, 0, 255)); };
    turns_[static_cast<size_t>(slot)].store(byte(turn.bars) | byte(turn.index) << 8 | byte(turn.count) << 16);
}

void Mixer::setMatched(bool on) noexcept { matched_.store(on); }

float Mixer::trimTarget(const PartRenderer* part) const noexcept
{
    return part && matched_.load(std::memory_order_relaxed) ? part->source().matchGain : 1.0f;
}

void Mixer::setClicks(bool on) noexcept { mutes_[kClickRing].store(!on); }

void Mixer::setMasterGain(float gain) noexcept { masterGain_.store(std::max(0.0f, gain)); }

void Mixer::setHoldEffects(dsp::HoldEffects::Held held) noexcept { holdEffects_.store(held); }

void Mixer::setEffectAmount(dsp::HoldEffects::Kind kind, float amount) noexcept
{
    effectAmounts_[static_cast<size_t>(kind)].store(std::clamp(amount, 0.0f, 1.0f));
}

void Mixer::setStutterBeats(double beats) noexcept { stutterBeats_.store(std::clamp(beats, 1.0 / 32.0, 1.0)); }

bool Mixer::swap(int slot, std::optional<PartSource> part)
{
    if (slot < 0 || slot >= kSlots || !active_.load()) return false;
    SwapRequest request{slot, nullptr, nullptr};
    if (part) {
        const auto source = std::make_shared<const PartSource>(std::move(*part));
        request.part = std::make_unique<PartRenderer>(source, deviceRate_.load(), kBlock);
        request.spare = std::make_unique<PartRenderer>(source, deviceRate_.load(), kBlock);
    }
    request.held = holdChanges_.load();
    request.order = ++requestOrder_;
    return swaps_.tryPush(std::move(request));
}

bool Mixer::remove(int slot)
{
    if (slot < 0 || slot >= kSlots || !active_.load()) return false;
    SwapRequest request{slot, nullptr, nullptr};
    request.now = true;
    request.held = holdChanges_.load();
    request.order = ++requestOrder_;
    return swaps_.tryPush(std::move(request));
}

bool Mixer::setSection(int slot, std::optional<PartSource::SectionLoop> loop)
{
    if (slot < 0 || slot >= kSlots || !active_.load()) return false;
    return sectionRequests_.tryPush(SectionRequest{slot, loop, holdChanges_.load(), ++requestOrder_});
}

void Mixer::holdChanges(bool hold, double landAt) noexcept
{
    if (!hold) landAt_.store(landAt, std::memory_order_relaxed);  // seen by the worker with the release
    holdChanges_.store(hold, std::memory_order_release);
}

double Mixer::pendingSectionBeat(int slot) const
{
    return slot >= 0 && slot < kSlots ? sectionBeats_[static_cast<size_t>(slot)].load() : std::nan("");
}

double Mixer::sectionProgress(int slot, double masterBeat) const noexcept
{
    if (slot < 0 || slot >= kSlots || !active_.load()) return -1.0;
    const auto& loop = sharedLoops_[static_cast<size_t>(slot)];
    const double length = loop.length.load(std::memory_order_relaxed);
    if (!(length > 0.0)) return -1.0;
    const double at = (masterBeat - loop.start.load(std::memory_order_relaxed)) / length;
    return at - std::floor(at);
}

double Mixer::beatsLeft(int slot, double masterBeat) const noexcept
{
    const double at = sectionProgress(slot, masterBeat);
    return at < 0.0 ? -1.0 : (1.0 - at) * sharedLoops_[static_cast<size_t>(slot)].length.load(std::memory_order_relaxed);
}

double Mixer::loopLength(int slot) const noexcept
{
    if (slot < 0 || slot >= kSlots || !active_.load()) return 0.0;
    return std::max(0.0, sharedLoops_[static_cast<size_t>(slot)].length.load(std::memory_order_relaxed));
}

void Mixer::setPhraseBars(int bars) noexcept { phraseBars_.store(std::clamp(bars, 1, 16)); }

double Mixer::pendingSwapBeat(int slot) const
{
    return slot >= 0 && slot < kSlots ? swapBeats_[static_cast<size_t>(slot)].load() : std::nan("");
}

double Mixer::masterBeat() const
{
    return startBeat_.load() + static_cast<double>(heardFrames_.load()) * beatsPerFrame_.load();
}

BeatClock Mixer::beatClock() const
{
    BeatClock c;
    const uint32_t generation = generation_.load(std::memory_order_acquire);
    c.playing = active_.load();
    c.sampleRate = deviceRate_.load();
    c.startBeat = startBeat_.load();
    c.beatsPerFrame = beatsPerFrame_.load();
    c.beatsPerBar = beatsPerBarShared_.load();
    c.latencyFrames = limiterLatency_.load();
    const bool sameStart = clockGeneration_.load(std::memory_order_acquire) == generation;
    const AudioClock::Reading reading = clock_.read();
    c.clockValid = sameStart && reading.valid;
    if (c.clockValid) {
        c.frames = reading.frames;
        c.nanos = reading.nanos;
    }
    return c;
}

std::array<float, Mixer::kSlots> Mixer::takeSlotLevels() noexcept
{
    std::array<float, kSlots> levels{};
    for (int s = 0; s < kSlots; ++s)
        levels[static_cast<size_t>(s)] = slotLevels_[static_cast<size_t>(s)].exchange(0.0f, std::memory_order_relaxed);
    return levels;
}

Mixer::Status Mixer::status()
{
    Status s;
    s.playing = active_.load();
    s.masterBeat = masterBeat();
    s.underruns = underruns_.load();
    s.peak = peak_.exchange(0.0f);
    s.limiterGain = limiterGain_.exchange(1.0f);
    return s;
}

void Mixer::workerLoop()
{
    const ProAudioPriority priority;
    const auto ahead = static_cast<int64_t>(kAheadSeconds * deviceRate_.load());
    while (!quit_.load()) {
        // Every ring gets the same frames, so the click ring's fill stands for all of them.
        if (rings_[kClickRing]->available() >= ahead) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        renderAhead();
    }
}

void Mixer::renderAhead()
{
    const double beatsPerFrame = beatsPerFrame_.load();
    const double fadeBeats = kFadeSeconds * deviceRate_.load() * beatsPerFrame;
    auto write = [&](AudioRing& ring) {
        int written = 0;
        while (written < kBlock && !quit_.load()) {  // callers leave room; this is a guard
            written += ring.write(workLeft_.data() + written, workRight_.data() + written, kBlock - written);
            if (written < kBlock) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    acceptChanges(fadeBeats);
    for (int s = 0; s < kSlots; ++s) {
        scheduleSection(s, fadeBeats);
        renderSlot(s);
        const auto i = static_cast<size_t>(s);
        if (auto& echo = echoes_[i]; echo.ringing()) {
            const int from = echoFrom_[i];
            echo.add(workLeft_.data() + from, workRight_.data() + from, static_cast<int>(kBlock) - from);
        }
        const PartRenderer* part = parts_[i].get();
        if (part) sharedLoops_[i].start.store((loops_[i] ? loops_[i]->start : 0.0) - part->partOffset(), std::memory_order_relaxed);
        sharedLoops_[i].length.store(!part ? 0.0 : loops_[i] ? loops_[i]->end - loops_[i]->start : wholeLength(*part), std::memory_order_relaxed);
        write(*rings_[static_cast<size_t>(s)]);
    }
    std::fill(workLeft_.begin(), workLeft_.end(), 0.0f);
    std::fill(workRight_.begin(), workRight_.end(), 0.0f);
    clicker_.add(workLeft_.data(), workRight_.data(), kBlock, workerBeat_, beatsPerFrame);
    workerBeat_ += kBlock * beatsPerFrame;
    write(*rings_[kClickRing]);  // last: once it has a block, every slot has it too
}

// Empties the request queues into changes_, keeping each slot's latest wishes.
void Mixer::collectChanges()
{
    SwapRequest swap;
    while (swaps_.tryPop(swap)) changes_[static_cast<size_t>(swap.slot)].swap = std::move(swap);
    SectionRequest section;
    while (sectionRequests_.tryPop(section)) changes_[static_cast<size_t>(section.slot)].section = section;
    for (auto& change : changes_)  // a new part comes with its own section: earlier changes are void
        if (change.swap && change.section && change.section->order < change.swap->order) change.section.reset();
}

// Takes new requests, unless they are being held: everything held is taken in the one pass after
// the release, so it all lands on the same bar line.
void Mixer::acceptChanges(double fadeBeats)
{
    // Read before collecting, so a request made before the release is never left behind.
    const bool hold = holdChanges_.load(std::memory_order_acquire);
    const double landAt = hold ? 0.0 : landAt_.load(std::memory_order_relaxed);
    collectChanges();
    int waiting = 0;
    for (size_t i = 0; i < changes_.size(); ++i) {
        auto& change = changes_[i];
        if (hold) {
            waiting += change.swap || change.section ? 1 : 0;
            continue;
        }
        // A crossfade under way is never cut short (that would click): a new part for the slot
        // waits for it to end, then lands on the bar line after.
        if (change.swap && pending_[i].active && pending_[i].started) continue;
        if (change.swap) acceptSwap(std::move(*change.swap), fadeBeats, landAt);
        if (change.section) acceptSection(*change.section, landAt);
        change = {};
    }
    heldCount_.store(waiting);
}

// The first bar line at or after `landAt` (0: none), if later than `line`.
static double notBefore(double line, double landAt, double bar) { return std::max(line, std::ceil(landAt / bar - 1e-9) * bar); }

// A swap lands on the first bar line its fade can still end on; a removal fades out from here
// (a held one lands on the bar line too, and not before `landAt`).
void Mixer::acceptSwap(SwapRequest request, double fadeBeats, double landAt)
{
    const auto i = static_cast<size_t>(request.slot);
    auto& pending = pending_[i];
    if (pending.active && pending.kind != PendingSwap::Kind::Swap) {
        // A section change or loop not finished: the new part replaces it (the spare goes too).
        sectionBeats_[i].store(std::nan(""));
    }
    const bool now = request.now && !request.held;
    const double line = static_cast<double>(beatsPerBar_ * (request.held ? 1 : swapBars_.load(std::memory_order_relaxed)));
    double bar = now ? workerBeat_ + fadeBeats : std::ceil((workerBeat_ + fadeBeats) / line) * line;
    if (request.held) bar = notBefore(bar, landAt, static_cast<double>(beatsPerBar_));
    const auto loop = request.part ? request.part->source().loop : std::nullopt;
    pending = {};  // a swap still waiting is replaced (and freed here)
    pending.active = true;
    pending.kind = PendingSwap::Kind::Swap;
    pending.part = std::move(request.part);
    pending.spare = std::move(request.spare);
    pending.loop = loop;
    pending.offset = loop ? loop->start - bar : wholeOffset(pending.part.get(), bar);  // a section starts on the bar line
    if (now) {  // a removal: out at once
        pending.fadeBeats = fadeBeats;
        pending.fadeStart = bar - fadeBeats;
    } else {
        setFade(pending, request.slot, bar, fadeBeats);
    }
    wanted_[i] = {};  // the new part comes with its own section
    swapBeats_[i].store(now ? std::nan("") : bar);
}

void Mixer::acceptSection(const SectionRequest& request, double landAt)
{
    const auto i = static_cast<size_t>(request.slot);
    auto& pending = pending_[i];
    if (request.held && pending.active && !pending.started && pending.kind == PendingSwap::Kind::Swap) {
        // The slot's new part has not come in yet: it comes in with this section.
        const double bar = swapBeats_[i].load();
        if (!std::isnan(bar)) {
            pending.loop = request.loop;
            pending.offset = request.loop ? request.loop->start - bar : wholeOffset(pending.part.get(), bar);
            return;
        }
    }
    wanted_[i] = {true, request.held, request.held ? landAt : 0.0, request.loop};
}

// Schedules a wanted section change (on the next phrase line; a held one on the next bar) or the loop back to the start of
// the section or song being played (on its last bar line), using the slot's spare renderer.
void Mixer::scheduleSection(int slot, double fadeBeats)
{
    const auto i = static_cast<size_t>(slot);
    auto& pending = pending_[i];
    auto& wanted = wanted_[i];
    const PartRenderer* part = parts_[i].get();
    const double beatsPerFrame = beatsPerFrame_.load(std::memory_order_relaxed);

    if (wanted.waiting) {
        if (!part) {
            wanted = {};  // silence has no sections
        } else if (wanted.loop == loops_[i] && (loops_[i] || part->partOffset() == wholeOffset(part, workerBeat_))) {
            wanted = {};  // already playing that
        } else if (!pending.active || (!pending.started && (pending.kind == PendingSwap::Kind::Wrap ||
                                                           (pending.kind == PendingSwap::Kind::Section && wanted.atBar)))) {
            const int bars = wanted.atBar ? 1 : phraseBars_.load(std::memory_order_relaxed);
            const double line = static_cast<double>(bars * beatsPerBar_);
            const double at = notBefore(std::ceil((workerBeat_ + fadeBeats) / line) * line, wanted.landAt, static_cast<double>(beatsPerBar_));
            if (pending.active) spares_[i] = std::move(pending.part);  // not started yet: not needed
            if (spares_[i]) {
                pending = {};
                pending.active = true;
                pending.kind = PendingSwap::Kind::Section;
                pending.part = std::move(spares_[i]);
                pending.loop = wanted.loop;
                pending.offset = wanted.loop ? wanted.loop->start - at : wholeOffset(pending.part.get(), at);
                setFade(pending, slot, at, fadeBeats);
                sectionBeats_[i].store(at);
            } else {
                pending = {};
            }
            wanted = {};
        }
    }
    if (!pending.active && part && spares_[i]) {
        const double first = loops_[i] ? loops_[i]->start : 0.0;
        const double end = loops_[i] ? loops_[i]->end : wholeLength(*part);
        const double wrap = end - part->partOffset();  // master beat where the section or song ends
        if (wrap - fadeBeats < workerBeat_ + 2.0 * kBlock * beatsPerFrame) {  // the fade starts within 2 blocks
            pending.active = true;
            pending.started = false;
            pending.kind = PendingSwap::Kind::Wrap;
            pending.part = std::move(spares_[i]);
            pending.loop = loops_[i];
            pending.offset = first - wrap;
            pending.fadeBeats = fadeBeats;  // the same sound going on: the quick one
            pending.blend = false;
            pending.fadeStart = wrap - fadeBeats;
        }
    }
}

double Mixer::wholeLength(const PartRenderer& part) const
{
    const PartSource& source = part.source();
    const double bar = static_cast<double>(beatsPerBar_);
    const double end = source.warp.masterBeat(static_cast<double>(source.channels[0].size()) / source.sampleRate);
    return std::max(1.0, std::ceil(end / bar - 1e-6)) * bar;
}

// Where a whole song that repeats from master beat 0 on is at `masterBeat`: its part beat minus the master's.
double Mixer::wholeOffset(const PartRenderer* part, double masterBeat) const
{
    if (!part || masterBeat < 0.0) return 0.0;
    const double length = wholeLength(*part);
    return -std::floor(masterBeat / length + 1e-9) * length;
}

// One block of a slot into workLeft_/workRight_, crossfading to a pending swap.
void Mixer::renderSlot(int slot)
{
    const auto i = static_cast<size_t>(slot);
    const double beatsPerFrame = beatsPerFrame_.load(std::memory_order_relaxed);
    auto renderInto = [&](PartRenderer* part, std::vector<float>& left, std::vector<float>& right) {
        if (part) {
            float* out[] = {left.data(), right.data()};
            part->render(out, kBlock);
        } else {
            std::fill(left.begin(), left.end(), 0.0f);
            std::fill(right.begin(), right.end(), 0.0f);
        }
    };
    auto& pending = pending_[i];
    echoFrom_[i] = 0;
    if (!parts_[i] && !pending.active) {  // an empty slot: silence, nothing to render
        std::fill(workLeft_.begin(), workLeft_.end(), 0.0f);
        std::fill(workRight_.begin(), workRight_.end(), 0.0f);
        return;
    }
    renderInto(parts_[i].get(), workLeft_, workRight_);
    // Match gain: moves to its target over the first 8 ms of the block, then holds.
    {
        float& trim = trims_[i];
        const float target = trimTarget(parts_[i].get());
        const auto rampFrames = std::max<size_t>(1, static_cast<size_t>(0.008 * clicker_.sampleRate));
        const float step = (target - trim) / static_cast<float>(rampFrames);
        for (size_t f = 0; f < kBlock; ++f) {
            trim = f < rampFrames ? trim + step : target;
            workLeft_[f] *= trim;
            workRight_[f] *= trim;
        }
        trim = target;
    }

    const double blockEnd = workerBeat_ + kBlock * beatsPerFrame;
    // Echo out: hears the part until the bar line its swap ends on, and rings out from there.
    int cutAt = static_cast<int>(kBlock);
    const double cutBeat = pending.fadeStart + pending.fadeBeats;
    const bool cut = pending.active && pending.kind == PendingSwap::Kind::Swap && echoOut_[i].load(std::memory_order_relaxed) &&
                     cutBeat >= workerBeat_ && cutBeat < blockEnd;
    if (cut) cutAt = std::clamp(static_cast<int>(std::ceil((cutBeat - workerBeat_) / beatsPerFrame)), 0, static_cast<int>(kBlock));
    echoes_[i].listen(workLeft_.data(), workRight_.data(), cutAt);
    if (cut) {
        echoes_[i].cut(1.0 / beatsPerFrame, beatsPerBar_ / beatsPerFrame);
        echoFrom_[i] = cutAt;
    }
    if (!pending.active || blockEnd <= pending.fadeStart) return;
    if (!pending.started) {  // the new part joins the grid at this block
        if (pending.part) pending.part->start(workerBeat_, beatsPerFrame, pending.offset);
        pending.started = true;
    }
    renderInto(pending.part.get(), swapLeft_, swapRight_);
    const float incomingTrim = trimTarget(pending.part.get());  // fades in anyway: no ramp
    for (size_t f = 0; f < kBlock; ++f) {
        const double beat = workerBeat_ + static_cast<double>(f) * beatsPerFrame;
        const double x = std::clamp((beat - pending.fadeStart) / pending.fadeBeats, 0.0, 1.0);
        // A blend keeps the loudness even across two different sounds (cos^2 + sin^2 = 1); the
        // quick fade is a straight line, right for the same sound going on (a loop).
        const auto in = static_cast<float>(pending.blend ? std::sin(0.5 * std::numbers::pi * x) : x);
        const auto out = static_cast<float>(pending.blend ? std::cos(0.5 * std::numbers::pi * x) : 1.0 - x);
        workLeft_[f] = workLeft_[f] * out + swapLeft_[f] * incomingTrim * in;
        workRight_[f] = workRight_[f] * out + swapRight_[f] * incomingTrim * in;
    }
    if (blockEnd >= pending.fadeStart + pending.fadeBeats) {  // done: the new part takes over
        if (pending.kind == PendingSwap::Kind::Swap) {
            parts_[i] = std::move(pending.part);  // the old part and its spare are freed here
            spares_[i] = std::move(pending.spare);
            swapBeats_[i].store(std::nan(""));
        } else {  // the spare takes over; the old renderer becomes the spare
            spares_[i] = std::move(parts_[i]);
            parts_[i] = std::move(pending.part);
            if (pending.kind == PendingSwap::Kind::Section) sectionBeats_[i].store(std::nan(""));
        }
        loops_[i] = pending.loop;
        trims_[i] = incomingTrim;
        pending = {};
    }
}

// The same sounds as Player's addClicks: Beat 1 a long loud 2 kHz beep, other beats a short 1 kHz tick.
void Mixer::Clicker::add(float* left, float* right, int frames, double beatStart, double beatsPerFrame) noexcept
{
    constexpr double kTwoPi = 6.283185307179586;
    const auto length = static_cast<int64_t>(0.12 * sampleRate);
    double beat = std::ceil(beatStart - 1e-9);  // first whole beat at or after this block's first frame
    auto nextClick = static_cast<int>(std::llround((beat - beatStart) / beatsPerFrame));
    for (int i = 0; i < frames; ++i) {
        if (i == nextClick) {
            const auto whole = static_cast<int64_t>(beat);
            beatOne = ((whole % beatsPerBar) + beatsPerBar) % beatsPerBar == 0;
            age = 0;
            beat += 1.0;
            nextClick = static_cast<int>(std::llround((beat - beatStart) / beatsPerFrame));
        }
        if (age < 0) continue;
        const double t = static_cast<double>(age) / sampleRate;
        const double frequency = beatOne ? 2000.0 : 1000.0;
        const double level = beatOne ? 0.8 : 0.2;
        const double decay = beatOne ? 0.040 : 0.005;
        const auto v = static_cast<float>(level * std::exp(-t / decay) * std::sin(kTwoPi * frequency * t));
        left[i] += v;
        right[i] += v;
        if (++age >= length) age = -1;
    }
}

void Mixer::prepare(double sampleRate, int /*maxBlockSize*/)
{
    deviceRate_.store(sampleRate);
    for (auto& ramp : slotRamps_) {
        ramp.prepare(sampleRate, kFadeSeconds);
        ramp.reset(0.0f);
    }
    for (auto& shaper : shapers_) shaper.prepare(sampleRate);
    masterRamp_.prepare(sampleRate, kFadeSeconds);
    masterRamp_.reset(0.0f);
    lowCut_.prepare(sampleRate, 30.0);
    limiter_.prepare(sampleRate);
    clickDelay_.assign(static_cast<size_t>(std::max(1, limiter_.latency())), 0.0f);
    limiterLatency_.store(limiter_.latency());
    effects_.prepare(sampleRate);
    killEq_.prepare(sampleRate);
    djFilterBus_.prepare(sampleRate);
    ducker_.prepare(sampleRate);
    clickDelayAt_ = 0;
}

void Mixer::render(float* const* out, int numChannels, int numFrames) noexcept
{
    const uint32_t generation = generation_.load(std::memory_order_acquire);
    if (generation != seenGeneration_) {  // a new start(): drop what is left of the old one
        seenGeneration_ = generation;
        for (int r = 0; r < kRings; ++r)
            rings_[static_cast<size_t>(r)]->skipTo(startPositions_[static_cast<size_t>(r)].load(std::memory_order_acquire));
        primed_ = false;
        masterRamp_.reset(0.0f);
        for (int r = 0; r < kRings; ++r) {
            const auto i = static_cast<size_t>(r);
            slotRamps_[i].reset(mutes_[i].load() ? 0.0f : gains_[i].load());
        }
        for (size_t s = 0; s < kSlots; ++s) shapers_[s].reset(thin_[s].load());
        lowCut_.reset();
        limiter_.reset();
        effects_.reset();
        killEq_.reset(kills_.load());
        djFilterBus_.reset(djFilter_.load());
        ducker_.reset();
        std::fill(clickDelay_.begin(), clickDelay_.end(), 0.0f);
        clickDelayAt_ = 0;
    }
    const bool active = active_.load(std::memory_order_acquire);
    masterRamp_.setTarget(active ? masterGain_.load(std::memory_order_relaxed) : 0.0f);
    if (!active && masterRamp_.isSettled() && masterRamp_.current() == 0.0f && !effects_.active()) {
        for (auto& ring : rings_) ring->skipTo(ring->writePosition());  // discard what the stopped worker left
        return;
    }
    // Read only what every ring has, so the slots never slip against each other.
    int64_t available = rings_[0]->available();
    for (const auto& ring : rings_) available = std::min(available, ring->available());
    if (active && !primed_) {  // wait for the worker to get ahead before the first sound
        if (available < static_cast<int64_t>(kAheadSeconds * 0.5 * deviceRate_.load(std::memory_order_relaxed))) return;
        primed_ = true;
    }
    const int frames = static_cast<int>(std::min<int64_t>({available, numFrames, kMaxDeviceBlock}));
    if (frames < numFrames && active) underruns_.fetch_add(1, std::memory_order_relaxed);
    if (frames <= 0) return;

    // The clock: the first frame of this block goes to the device now.
    clock_.publish(heardFrames_.load(std::memory_order_relaxed), AudioClock::nowNanos());
    clockGeneration_.store(seenGeneration_, std::memory_order_release);

    // Master gain per frame (it carries the start/stop fade too), shared by the slots and clicks.
    for (int f = 0; f < frames; ++f) masterGains_[static_cast<size_t>(f)] = masterRamp_.next();
    const bool record = recorder_.beginBlock();
    const bool recordStems = record && recorder_.wantsStems();

    const double bpf = beatsPerFrame_.load(std::memory_order_relaxed);
    const double firstBeat = startBeat_.load(std::memory_order_relaxed) + static_cast<double>(heardFrames_.load(std::memory_order_relaxed)) * bpf;
    std::fill_n(busLeft_.begin(), frames, 0.0f);
    std::fill_n(busRight_.begin(), frames, 0.0f);
    // The drums first: the other slots follow them when ducking is on.
    ducker_.setOn(ducking_.load(std::memory_order_relaxed));
    const bool duck = !ducker_.off() || ducking_.load(std::memory_order_relaxed);
    std::array<bool, kRings> isDrums{};
    for (size_t s = 0; s < kSlots; ++s) isDrums[s] = duck && drums_[s].load(std::memory_order_relaxed);
    std::array<int, kRings> order{};
    int placed = 0;
    for (const bool drums : {true, false})
        for (int r = 0; r < kRings; ++r)
            if (isDrums[static_cast<size_t>(r)] == drums) order[static_cast<size_t>(placed++)] = r;
    if (duck) {
        std::fill_n(duckLeft_.begin(), frames, 0.0f);
        std::fill_n(duckRight_.begin(), frames, 0.0f);
    }
    bool ducked = false;  // the gains are worked out
    for (const int r : order) {
        const auto i = static_cast<size_t>(r);
        if (duck && !ducked && !isDrums[i]) {
            for (size_t k = 0; k < static_cast<size_t>(frames); ++k) duckGains_[k] = ducker_.next({duckLeft_[k], duckRight_[k]});
            ducked = true;
        }
        rings_[i]->read(readLeft_.data(), readRight_.data(), frames);
        auto& ramp = slotRamps_[i];
        ramp.setTarget(mutes_[i].load(std::memory_order_relaxed) ? 0.0f : gains_[i].load(std::memory_order_relaxed));
        if (r == kClickRing) {  // mono; goes around the limiter, see below
            for (int f = 0; f < frames; ++f) {
                const auto k = static_cast<size_t>(f);
                clicks_[k] = readLeft_[k] * ramp.next() * masterGains_[k];
            }
            continue;
        }
        const std::uint32_t packed = turns_[i].load(std::memory_order_relaxed);
        const dsp::Turn turn{static_cast<int>(packed & 255u), static_cast<int>(packed >> 8 & 255u), static_cast<int>(packed >> 16 & 255u)};
        const auto& shared = moves_[i];
        const int kind = shared.kind.load(std::memory_order_acquire);
        const dsp::Move move{static_cast<dsp::Move::Kind>(kind & 3), kind >= 4, shared.start.load(std::memory_order_relaxed),
                             shared.end.load(std::memory_order_relaxed)};
        shapers_[i].move(readLeft_.data(), readRight_.data(), frames, move, firstBeat, bpf);
        shapers_[i].process(readLeft_.data(), readRight_.data(), frames, thin_[i].load(std::memory_order_relaxed), turn, firstBeat, bpf,
                            beatsPerBarShared_.load(std::memory_order_relaxed));
        float level = 0.0f;
        for (int f = 0; f < frames; ++f) {
            const auto k = static_cast<size_t>(f);
            const float g = ramp.next() * masterGains_[k];
            slotLeft_[k] = readLeft_[k] * g;
            slotRight_[k] = readRight_[k] * g;
            if (duck && isDrums[i]) {
                duckLeft_[k] += slotLeft_[k];
                duckRight_[k] += slotRight_[k];
            } else if (duck) {
                slotLeft_[k] *= duckGains_[k];
                slotRight_[k] *= duckGains_[k];
            }
            busLeft_[k] += slotLeft_[k];
            busRight_[k] += slotRight_[k];
            level = std::max({level, std::abs(slotLeft_[k]), std::abs(slotRight_[k])});
        }
        if (level > slotLevels_[i].load(std::memory_order_relaxed)) slotLevels_[i].store(level, std::memory_order_relaxed);
        if (recordStems) recorder_.pushStem(r, slotLeft_.data(), slotRight_.data(), frames);
    }
    // Hold effects: the live mix keeps running underneath, so a release lands in time.
    const dsp::HoldEffects::Held held = active ? holdEffects_.load(std::memory_order_relaxed) : 0u;
    dsp::EffectTime time;
    time.framesPerBeat = bpf > 0.0 ? 1.0 / bpf : deviceRate_.load(std::memory_order_relaxed);
    time.beat = firstBeat;
    time.stutterBeats = stutterBeats_.load(std::memory_order_relaxed);
    for (size_t k = 0; k < effectAmounts_.size(); ++k)
        effects_.setAmount(static_cast<dsp::HoldEffects::Kind>(k), effectAmounts_[k].load(std::memory_order_relaxed));
    effects_.process(busLeft_.data(), busRight_.data(), frames, held, time, active);  // always: it keeps the past for the next press
    float* bus[] = {busLeft_.data(), busRight_.data()};
    killEq_.process(busLeft_.data(), busRight_.data(), frames, kills_.load(std::memory_order_relaxed));
    djFilterBus_.process(busLeft_.data(), busRight_.data(), frames, djFilter_.load(std::memory_order_relaxed));
    lowCut_.process(bus, 2, frames);
    limiter_.process(bus, 2, frames);
    if (record) recorder_.pushMix(busLeft_.data(), busRight_.data(), frames);
    recorder_.endBlock();

    // The metronome skips the limiter (so it is never recorded and never pumps the mix), delayed
    // by the limiter's latency so it stays on the beat it marks.
    float peak = 0.0f;
    for (int f = 0; f < frames; ++f) {
        const auto i = static_cast<size_t>(f);
        peak = std::max({peak, std::abs(busLeft_[i]), std::abs(busRight_[i])});
        const float click = clickDelay_[clickDelayAt_];
        clickDelay_[clickDelayAt_] = clicks_[i];
        if (++clickDelayAt_ == clickDelay_.size()) clickDelayAt_ = 0;
        out[0][f] += busLeft_[i] + click;
        if (numChannels > 1) out[1][f] += busRight_[i] + click;
    }
    heardFrames_.fetch_add(frames, std::memory_order_relaxed);
    if (peak > peak_.load(std::memory_order_relaxed)) peak_.store(peak, std::memory_order_relaxed);
    const float gain = limiter_.currentGain();
    if (gain < limiterGain_.load(std::memory_order_relaxed)) limiterGain_.store(gain, std::memory_order_relaxed);
}

}  // namespace sinter
