#include "session/vocal_end.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sinter::session {

namespace {

// The bands where a voice lives (400 Hz to 6 kHz): most drum and bass bleed sits outside them.
constexpr int kFirstVoiceBand = 3, kLastVoiceBand = 5;
static_assert(kLastVoiceBand < analysis::kFeatureBands);

// The share of the loop's frames that are louder than its "loud level".
constexpr double kLoudShare = 0.1;

double framePower(const analysis::FeatureFrames& frames, int f)
{
    double sum = 0.0;
    for (int b = kFirstVoiceBand; b <= kLastVoiceBand; ++b) sum += frames.power[static_cast<size_t>(f * analysis::kFeatureBands + b)];
    return sum;
}

// The frames that overlap [start, end) seconds, as [first, last); empty if none.
std::pair<int, int> overlapping(const analysis::FeatureFrames& frames, double start, double end)
{
    const double hop = frames.hopSeconds;
    if (!(hop > 0.0) || !(end > start)) return {0, 0};
    const int first = std::max(0, static_cast<int>(std::floor(start / hop)));
    const int last = std::min(frames.frames(), static_cast<int>(std::ceil(end / hop)));
    return {first, std::max(first, last)};
}

// The loudest frame overlapping [start, end) seconds.
double peakPower(const analysis::FeatureFrames& frames, double start, double end)
{
    const auto [first, last] = overlapping(frames, start, end);
    double peak = 0.0;
    for (int f = first; f < last; ++f) peak = std::max(peak, framePower(frames, f));
    return peak;
}

// The loudest frame between two part beats, wrapping round the loop.
double peakInBeats(const PlayingVocal& v, double from, double to)
{
    const auto& frames = *v.frames;
    const auto seconds = [&](double beat) { return v.warp->sourceTime(beat); };
    if (to <= v.loopEnd) return peakPower(frames, seconds(from), seconds(to));
    const double wrapped = v.loopStart + std::min(to - v.loopEnd, v.loopEnd - v.loopStart);
    return std::max(peakPower(frames, seconds(from), seconds(v.loopEnd)), peakPower(frames, seconds(v.loopStart), seconds(wrapped)));
}

// The vocal's loud level in its loop: most frames are under it.
double loudLevel(const PlayingVocal& v)
{
    const auto [first, last] = overlapping(*v.frames, v.warp->sourceTime(v.loopStart), v.warp->sourceTime(v.loopEnd));
    std::vector<double> powers;
    powers.reserve(static_cast<size_t>(last - first));
    for (int f = first; f < last; ++f) powers.push_back(framePower(*v.frames, f));
    if (powers.empty()) return 0.0;
    const auto at = powers.begin() + static_cast<std::ptrdiff_t>(std::floor((1.0 - kLoudShare) * static_cast<double>(powers.size() - 1)));
    std::nth_element(powers.begin(), at, powers.end());
    return *at;
}

double nextBarLine(double masterBeat, int beatsPerBar)
{
    const double bar = std::max(1, beatsPerBar);
    return (std::floor(masterBeat / bar) + 1.0) * bar;
}

bool usable(const PlayingVocal& v)
{
    return v.frames && v.warp && v.frames->frames() > 0 && v.gain > 0.0f && v.loopEnd > v.loopStart;
}

}  // namespace

double voicePower(const analysis::FeatureFrames& frames, double start, double end, float gain)
{
    const auto [first, last] = overlapping(frames, start, end);
    if (first == last) return 0.0;
    double sum = 0.0;
    for (int f = first; f < last; ++f) sum += framePower(frames, f);
    return sum / static_cast<double>(last - first) * static_cast<double>(gain) * static_cast<double>(gain);
}

double afterVocalBeat(const PlayingVocal& vocal, double masterBeat, int beatsPerBar)
{
    const double next = nextBarLine(masterBeat, beatsPerBar);
    if (!usable(vocal)) return next;
    const double loud = loudLevel(vocal);
    if (!(loud > 0.0)) return next;  // silent all through its loop
    const double quiet = loud * std::pow(10.0, -kVocalQuietDb / 10.0);
    const double bar = std::max(1, beatsPerBar);
    const double loopEnd = masterBeat + (vocal.loopEnd - vocal.partBeat);  // in master beats
    for (double line = next; line < loopEnd - 1e-6; line += bar) {
        const double at = vocal.partBeat + (line - masterBeat);  // the line in part beats
        if (peakInBeats(vocal, std::max(vocal.loopStart, at - 1.0), at) <= quiet && peakInBeats(vocal, at, at + 1.0) <= quiet)
            return line;
    }
    return loopEnd;
}

double sceneLandingBeat(std::span<const PlayingVocal> vocals, int chosen, double masterBeat, int beatsPerBar)
{
    const PlayingVocal* pick = nullptr;
    if (chosen >= 0 && chosen < static_cast<int>(vocals.size()) && usable(vocals[static_cast<size_t>(chosen)])) {
        pick = &vocals[static_cast<size_t>(chosen)];
    } else {  // the loudest around now, a beat each side
        double best = -1.0;
        for (const auto& v : vocals) {
            if (!usable(v)) continue;
            const double now = voicePower(*v.frames, v.warp->sourceTime(v.partBeat - 1.0), v.warp->sourceTime(v.partBeat + 1.0), v.gain);
            if (now > best) {
                best = now;
                pick = &v;
            }
        }
    }
    return pick ? afterVocalBeat(*pick, masterBeat, beatsPerBar) : nextBarLine(masterBeat, beatsPerBar);
}

}  // namespace sinter::session
