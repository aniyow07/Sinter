#pragma once

// History: the last seconds of a stereo signal, read by absolute frame number. Frames before the
// start are silent.

#include "dsp/effects/effect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sinter::dsp {

class History {
public:
    void prepare(double seconds, double sampleRate)
    {
        const auto n = static_cast<size_t>(std::ceil(seconds * sampleRate)) + 2;
        left_.assign(n, 0.0f);
        right_.assign(n, 0.0f);
        written_ = 0;
    }
    void reset() noexcept { written_ = 0; }  // old frames are never read again
    int64_t written() const noexcept { return written_; }
    int64_t size() const noexcept { return static_cast<int64_t>(left_.size()); }

    void push(Stereo s) noexcept
    {
        const auto i = static_cast<size_t>(written_ % size());
        left_[i] = s.l;
        right_[i] = s.r;
        ++written_;
    }
    Stereo at(int64_t frame) const noexcept
    {
        if (frame < 0 || frame >= written_) return {};
        const auto i = static_cast<size_t>(frame % size());
        return {left_[i], right_[i]};
    }
    Stereo between(double frame) const noexcept  // linear interpolation
    {
        const double whole = std::floor(frame);
        const auto f = static_cast<float>(frame - whole);
        const auto i = static_cast<int64_t>(whole);
        const Stereo a = at(i);
        if (f == 0.0f) return a;
        const Stereo b = at(i + 1);
        return {a.l + f * (b.l - a.l), a.r + f * (b.r - a.r)};
    }

private:
    std::vector<float> left_, right_;
    int64_t written_ = 0;
};

}  // namespace sinter::dsp
