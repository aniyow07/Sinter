#include "dsp/beat_warp.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sinter::dsp {

BeatWarp::BeatWarp(std::span<const double> beats, int firstDownbeat, double sourceBeatsPerMasterBeat)
    : beats_(beats.begin(), beats.end()), first_(firstDownbeat), perMaster_(sourceBeatsPerMasterBeat)
{
    if (beats_.size() < 2) throw std::invalid_argument("BeatWarp: needs at least 2 beats");
    if (firstDownbeat < 0 || static_cast<size_t>(firstDownbeat) >= beats_.size())
        throw std::invalid_argument("BeatWarp: Beat 1 index out of range");
    std::vector<double> d;
    for (size_t i = 1; i < beats_.size(); ++i) d.push_back(beats_[i] - beats_[i - 1]);
    std::sort(d.begin(), d.end());
    const size_t n = d.size();
    median_ = n % 2 ? d[n / 2] : 0.5 * (d[n / 2 - 1] + d[n / 2]);
    if (!(median_ > 0.0)) throw std::invalid_argument("BeatWarp: beats must be ascending");
}

double BeatWarp::sourceTime(double masterBeat) const
{
    const double s = first_ + masterBeat * perMaster_;  // position in the part's own beats
    const auto last = static_cast<double>(beats_.size() - 1);
    if (s <= 0.0) return beats_.front() + s * median_;
    if (s >= last) return beats_.back() + (s - last) * median_;
    const auto i = static_cast<size_t>(s);
    const double frac = s - static_cast<double>(i);
    return beats_[i] + frac * (beats_[i + 1] - beats_[i]);
}

double BeatWarp::masterBeat(double seconds) const
{
    double s = 0.0;  // position in the part's own beats
    if (seconds <= beats_.front()) {
        s = (seconds - beats_.front()) / median_;
    } else if (seconds >= beats_.back()) {
        s = static_cast<double>(beats_.size() - 1) + (seconds - beats_.back()) / median_;
    } else {
        const auto i = static_cast<size_t>(std::upper_bound(beats_.begin(), beats_.end(), seconds) - beats_.begin()) - 1;
        s = static_cast<double>(i) + (seconds - beats_[i]) / (beats_[i + 1] - beats_[i]);
    }
    return (s - first_) / perMaster_;
}

namespace {

double medianGap(std::span<const double> beats)
{
    std::vector<double> d;
    for (size_t i = 1; i < beats.size(); ++i) d.push_back(beats[i] - beats[i - 1]);
    std::sort(d.begin(), d.end());
    const size_t n = d.size();
    return n % 2 ? d[n / 2] : 0.5 * (d[n / 2 - 1] + d[n / 2]);
}

}  // namespace

CleanedBeats cleanBeats(std::span<const double> beats, int firstDownbeat)
{
    CleanedBeats out;
    if (beats.size() < 3) {
        out.beats.assign(beats.begin(), beats.end());
        out.firstDownbeat = firstDownbeat;
        return out;
    }
    const double period = medianGap(beats);
    const double downbeatTime = beats[static_cast<size_t>(std::clamp(firstDownbeat, 0, static_cast<int>(beats.size()) - 1))];

    // 1. Drop extra beats (never the downbeat itself: drop its too-close neighbour instead).
    std::vector<double> kept{beats.front()};
    for (size_t i = 1; i < beats.size(); ++i) {
        if (beats[i] - kept.back() >= 0.6 * period) kept.push_back(beats[i]);
        else if (beats[i] == downbeatTime) kept.back() = beats[i];
    }
    // 2. Fill skipped beats.
    std::vector<double> filled{kept.front()};
    for (size_t i = 1; i < kept.size(); ++i) {
        const double gap = kept[i] - kept[i - 1];
        const int n = std::max(1, static_cast<int>(std::lround(gap / period)));
        for (int k = 1; k < n; ++k) filled.push_back(kept[i - 1] + gap * k / n);
        filled.push_back(kept[i]);
    }
    // 3. Smooth: least-squares line through beats i-4..i+4 (time against index), evaluated at i.
    constexpr int kHalf = 4;
    const auto count = static_cast<int>(filled.size());
    out.beats.resize(filled.size());
    for (int i = 0; i < count; ++i) {
        const int lo = std::max(0, i - kHalf), hi = std::min(count - 1, i + kHalf);
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        const int m = hi - lo + 1;
        for (int j = lo; j <= hi; ++j) {
            const double x = j - i, y = filled[static_cast<size_t>(j)];
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
        }
        const double slope = (m * sxy - sx * sy) / (m * sxx - sx * sx);
        out.beats[static_cast<size_t>(i)] = (sy - slope * sx) / m;  // the line at x = 0
    }
    for (size_t i = 1; i < out.beats.size(); ++i)  // keep them ascending whatever happens
        out.beats[i] = std::max(out.beats[i], out.beats[i - 1] + 0.25 * period);

    out.firstDownbeat = static_cast<int>(
        std::min_element(out.beats.begin(), out.beats.end(),
                         [&](double a, double b) { return std::abs(a - downbeatTime) < std::abs(b - downbeatTime); }) -
        out.beats.begin());
    return out;
}

double halfOrDoubleTime(double partBpm, double masterBpm)
{
    double best = 1.0, bestDistance = 1e9;
    for (const double f : {1.0, 0.5, 2.0}) {
        const double distance = std::abs(std::log(stretchRatio(partBpm, masterBpm, f)));
        if (distance < bestDistance - 1e-9) {
            best = f;
            bestDistance = distance;
        }
    }
    return best;
}

double stretchRatio(double partBpm, double masterBpm, double sourceBeatsPerMasterBeat)
{
    return masterBpm / (partBpm / sourceBeatsPerMasterBeat);
}

}  // namespace sinter::dsp
