#include "library/pad_wave.h"

#include <algorithm>
#include <cmath>

namespace sinter::library {

TimeRange playedRange(const SongEntry& song, int section)
{
    if (section >= 0 && section < static_cast<int>(song.sections.size())) {
        const auto& s = song.sections[static_cast<size_t>(section)];
        return {s.start, s.end};
    }
    TimeRange whole{0.0, song.durationSeconds};
    if (song.beats && !song.beats->downbeats.empty()) {
        const auto first = song.beats->downbeats.front();
        if (first >= 0 && static_cast<size_t>(first) < song.beats->beats.size()) whole.start = song.beats->beats[static_cast<size_t>(first)];
    }
    return whole;
}

std::vector<float> padWave(const StemRecord& stem, TimeRange range, int count)
{
    if (!stem.features || count <= 0 || !(range.end > range.start)) return {};
    const auto& f = *stem.features;
    const int frames = f.frames();
    const auto power = [&](int frame) {
        float sum = 0.0f;
        for (int b = 0; b < analysis::kFeatureBands; ++b) sum += f.power[static_cast<size_t>(frame * analysis::kFeatureBands + b)];
        return sum;
    };
    float loudest = 0.0f;
    for (int i = 0; i < frames; ++i) loudest = std::max(loudest, power(i));
    if (!(loudest > 1e-9f)) return {};
    std::vector<float> wave(static_cast<size_t>(count), 0.0f);
    const double step = (range.end - range.start) / count;
    for (int i = 0; i < count; ++i) {
        const double from = (range.start + i * step) / f.hopSeconds, to = from + step / f.hopSeconds;
        const int first = std::max(0, static_cast<int>(std::floor(from)));
        const int last = std::min(frames - 1, std::max(first, static_cast<int>(std::ceil(to)) - 1));
        float top = 0.0f;
        for (int k = first; k <= last; ++k) top = std::max(top, power(k));
        wave[static_cast<size_t>(i)] = std::sqrt(top / loudest);
    }
    return wave;
}

}  // namespace sinter::library
