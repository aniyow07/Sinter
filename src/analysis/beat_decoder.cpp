#include "analysis/beat_decoder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace sinter::analysis {

namespace {

constexpr double kNegInf = -std::numeric_limits<double>::infinity();

// numpy's round: half to even (the default floating-point rounding mode).
double roundEven(double x) { return std::nearbyint(x); }

double median(std::vector<double> v)
{
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

std::vector<double> diffs(std::span<const double> x)
{
    std::vector<double> d;
    for (size_t i = 1; i < x.size(); ++i) d.push_back(x[i] - x[i - 1]);
    return d;
}

double logAddExp(double a, double b)
{
    if (a == kNegInf) return b;
    if (b == kNegInf) return a;
    const double m = std::max(a, b);
    return m + std::log(std::exp(a - m) + std::exp(b - m));
}

}  // namespace

double viterbiBeats(std::span<const double> beat, std::span<const double> down, int meter, const DecoderConfig& c,
                    std::vector<int>& frames, std::vector<char>& isDown)
{
    const int lo = static_cast<int>(std::floor(60.0 * c.fps / c.maxBpm));
    const int hi = static_cast<int>(std::ceil(60.0 * c.fps / c.minBpm));
    const int k = hi - lo + 1;
    std::vector<int> intervals(static_cast<size_t>(k)), offsets(static_cast<size_t>(k) + 1, 0);
    for (int i = 0; i < k; ++i) {
        intervals[static_cast<size_t>(i)] = lo + i;
        offsets[static_cast<size_t>(i) + 1] = offsets[static_cast<size_t>(i)] + (lo + i) * meter;
    }
    const int size = offsets.back();
    // Per state: observation class (0 none, 1 beat, 2 downbeat), position, interval, and the
    // index among beat starts (-1 if not a beat start).
    std::vector<std::uint8_t> obs(static_cast<size_t>(size));
    std::vector<int> posOf(static_cast<size_t>(size)), intOf(static_cast<size_t>(size)), startIndex(static_cast<size_t>(size), -1);
    int starts = 0;
    for (int i = 0; i < k; ++i) {
        const int t = intervals[static_cast<size_t>(i)];
        for (int p = 0; p < t * meter; ++p) {
            const auto s = static_cast<size_t>(offsets[static_cast<size_t>(i)] + p);
            posOf[s] = p;
            intOf[s] = t;
            const bool zone = static_cast<double>(p % t) < std::max(1.0, t / c.obsLambda);
            obs[s] = !zone ? 0 : p < t ? 2 : 1;
            if (p % t == 0) startIndex[s] = starts++;
        }
    }
    // Tempo change at a beat boundary: from interval i to j, log-normalised per row.
    std::vector<double> trans(static_cast<size_t>(k * k));
    for (int i = 0; i < k; ++i) {
        double norm = kNegInf;
        for (int j = 0; j < k; ++j) {
            const double r = static_cast<double>(intervals[static_cast<size_t>(j)]) / intervals[static_cast<size_t>(i)];
            trans[static_cast<size_t>(i * k + j)] = -c.tempoLambda * std::abs(r - 1.0);
            norm = logAddExp(norm, trans[static_cast<size_t>(i * k + j)]);
        }
        for (int j = 0; j < k; ++j) trans[static_cast<size_t>(i * k + j)] -= norm;
    }

    const size_t n = beat.size();
    auto observe = [&](size_t f, double (&out)[3]) {
        const double beatOnly = std::clamp(beat[f] - down[f], 1e-7, 1.0);
        const double downs = std::clamp(down[f], 1e-7, 1.0);
        const double none = std::clamp((1.0 - beatOnly - downs) / (c.obsLambda - 1.0), 1e-7, 1.0);
        out[0] = std::log(none);
        out[1] = std::log(beatOnly);
        out[2] = std::log(downs);
    };

    std::vector<std::int32_t> back(n * static_cast<size_t>(starts), 0);
    std::vector<double> score(static_cast<size_t>(size)), next(static_cast<size_t>(size));
    double o[3];
    observe(0, o);
    const double init = -std::log(static_cast<double>(size));
    for (size_t s = 0; s < score.size(); ++s) score[s] = init + o[obs[s]];
    std::vector<int> src(static_cast<size_t>(k));
    for (size_t f = 1; f < n; ++f) {
        for (size_t s = 0; s < score.size(); ++s)
            if (startIndex[s] < 0) next[s] = score[s - 1];
        for (int b = 0; b < meter; ++b) {
            const int prevBeat = (b - 1 + meter) % meter;
            for (int i = 0; i < k; ++i)
                src[static_cast<size_t>(i)] = offsets[static_cast<size_t>(i)] + (prevBeat + 1) * intervals[static_cast<size_t>(i)] - 1;
            for (int j = 0; j < k; ++j) {
                double best = kNegInf;
                int from = 0;
                for (int i = 0; i < k; ++i) {
                    const double v = score[static_cast<size_t>(src[static_cast<size_t>(i)])] + trans[static_cast<size_t>(i * k + j)];
                    if (v > best) {  // the first maximum, like numpy argmax
                        best = v;
                        from = i;
                    }
                }
                const auto dst = static_cast<size_t>(offsets[static_cast<size_t>(j)] + b * intervals[static_cast<size_t>(j)]);
                next[dst] = best;
                back[f * static_cast<size_t>(starts) + static_cast<size_t>(startIndex[dst])] = src[static_cast<size_t>(from)];
            }
        }
        observe(f, o);
        for (size_t s = 0; s < score.size(); ++s) score[s] = next[s] + o[obs[s]];
    }

    size_t state = 0;
    for (size_t s = 1; s < score.size(); ++s)
        if (score[s] > score[state]) state = s;
    const double total = score[state];
    std::vector<int> path(n);
    path[n - 1] = static_cast<int>(state);
    for (size_t f = n - 1; f > 0; --f) {
        const auto st = static_cast<size_t>(path[f]);
        path[f - 1] = startIndex[st] >= 0 ? back[f * static_cast<size_t>(starts) + static_cast<size_t>(startIndex[st])]
                                          : static_cast<int>(st) - 1;
    }
    frames.clear();
    isDown.clear();
    for (size_t f = 0; f < n; ++f) {
        const auto st = static_cast<size_t>(path[f]);
        if (posOf[st] % intOf[st] == 0) {
            frames.push_back(static_cast<int>(f));
            isDown.push_back(posOf[st] == 0 ? 1 : 0);
        }
    }
    return total;
}

namespace {

void splitLong(std::vector<double>& frames, std::vector<char>& isDown)
{
    if (frames.size() < 3) return;
    const double period = median(diffs(frames));
    std::vector<double> f{frames[0]};
    std::vector<char> d{isDown[0]};
    for (size_t i = 1; i < frames.size(); ++i) {
        const double gap = frames[i] - frames[i - 1];
        const int n = static_cast<int>(roundEven(gap / period));
        for (int j = 1; j < n; ++j) {
            f.push_back(frames[i - 1] + gap * j / n);
            d.push_back(0);
        }
        f.push_back(frames[i]);
        d.push_back(isDown[i]);
    }
    frames = std::move(f);
    isDown = std::move(d);
}

void fillGaps(std::vector<double>& frames, std::vector<char>& isDown, std::span<const double> beat, int meter,
              const DecoderConfig& c)
{
    const auto n = static_cast<int>(beat.size());
    std::vector<char> clear(frames.size());
    for (size_t i = 0; i < frames.size(); ++i) {
        const int f = static_cast<int>(frames[i]);
        double m = kNegInf;
        for (int j = std::max(0, f - 2); j < std::min(n, f + 3); ++j) m = std::max(m, beat[static_cast<size_t>(j)]);
        clear[i] = m >= c.clear;
    }
    std::vector<size_t> anchors;
    for (size_t i = 0; i < clear.size(); ++i)
        if (clear[i]) anchors.push_back(i);
    if (anchors.empty()) {  // no clear beat anywhere: no beats
        frames.clear();
        isDown.clear();
        return;
    }
    const size_t first = anchors.front(), last = anchors.back();
    // Trimmed copies (indices relative to `first`).
    std::vector<double> fr(frames.begin() + static_cast<ptrdiff_t>(first), frames.begin() + static_cast<ptrdiff_t>(last) + 1);
    std::vector<char> dn(isDown.begin() + static_cast<ptrdiff_t>(first), isDown.begin() + static_cast<ptrdiff_t>(last) + 1);
    for (auto& a : anchors) a -= first;
    const double period = fr.size() > 1 ? median(diffs(fr)) : 0.0;

    std::vector<double> outF{fr[0]};
    std::vector<char> outD{dn[0]};
    for (size_t x = 0; x + 1 < anchors.size(); ++x) {
        const size_t a = anchors[x], b = anchors[x + 1];
        const auto count = static_cast<int>(b - a);
        if (count >= c.gapBeats) {
            const double span = fr[b] - fr[a];
            const double beatLength = fr.size() > 1 ? period : span / count;
            const double want = span / beatLength;
            int beats = count + static_cast<int>(roundEven((want - count) / meter)) * meter;
            beats = std::max(beats, count >= meter ? meter : count);
            const double step = span / beats;
            int phase = 0;
            for (size_t i = a; i <= b; ++i)
                if (dn[i]) {
                    phase = static_cast<int>(i - a);
                    break;
                }
            for (int j = 1; j <= beats; ++j) {
                outF.push_back(fr[a] + j * step);
                outD.push_back(j < beats ? (((j - phase) % meter + meter) % meter == 0) : dn[b]);
            }
        } else {
            for (size_t i = a + 1; i <= b; ++i) {
                outF.push_back(fr[i]);
                outD.push_back(dn[i]);
            }
        }
    }
    frames = std::move(outF);
    isDown = std::move(outD);
    splitLong(frames, isDown);
}

void refine(std::vector<double>& frames, std::span<const double> beat, const DecoderConfig& c)
{
    const auto n = static_cast<int>(beat.size());
    for (double& f : frames) {
        const auto centre = static_cast<int>(roundEven(f));
        const int lo = std::max(1, centre - c.refineFrames), hi = std::min(n - 2, centre + c.refineFrames);
        if (lo > hi) continue;
        int m = lo;
        for (int i = lo + 1; i <= hi; ++i)
            if (beat[static_cast<size_t>(i)] > beat[static_cast<size_t>(m)]) m = i;
        const double a = beat[static_cast<size_t>(m) - 1], b = beat[static_cast<size_t>(m)], d = beat[static_cast<size_t>(m) + 1];
        if (b < c.clear || !(b >= a && b >= d)) continue;
        const double denom = a - 2.0 * b + d;
        f = m + (denom != 0.0 ? 0.5 * (a - d) / denom : 0.0);
    }
}

}  // namespace

DecodedBeats decodeBeats(std::span<const double> beat, std::span<const double> down, const DecoderConfig& c)
{
    if (beat.size() != down.size()) throw std::invalid_argument("decodeBeats: beat and downbeat lengths differ");
    DecodedBeats out;
    if (beat.size() < 2) return out;
    double bestScore = kNegInf;
    std::vector<int> bestFrames;
    std::vector<char> bestDown;
    for (const int meter : c.meters) {
        std::vector<int> frames;
        std::vector<char> isDown;
        const double total = viterbiBeats(beat, down, meter, c, frames, isDown);
        if (bestFrames.empty() || total > bestScore) {
            bestScore = total;
            bestFrames = std::move(frames);
            bestDown = std::move(isDown);
            out.meter = meter;
        }
    }
    std::vector<double> frames(bestFrames.begin(), bestFrames.end());
    fillGaps(frames, bestDown, beat, out.meter, c);
    refine(frames, beat, c);
    for (size_t i = 0; i < frames.size(); ++i) {
        out.beats.push_back(frames[i] / c.fps);
        if (bestDown[i]) out.downbeats.push_back(frames[i] / c.fps);
    }
    return out;
}

std::vector<double> combineActivations(std::span<const double> mix, std::span<const double> drums)
{
    const size_t n = std::min(mix.size(), drums.size());
    std::vector<double> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = std::max(mix[i], drums[i]);
    return out;
}

}  // namespace sinter::analysis
