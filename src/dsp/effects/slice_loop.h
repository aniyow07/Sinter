#pragma once

// SliceLoop: copies the slice before a press and repeats it, forwards or backwards. Each repeat
// has a short fade at its edges, so the loop point never clicks.

#include "dsp/effects/history.h"

namespace sinter::dsp {

class SliceLoop {
public:
    static constexpr double kFadeSeconds = 0.002;
    static constexpr double kLongestSeconds = 1.0;

    void prepare(double sampleRate)
    {
        rate_ = sampleRate;
        history_.prepare(kLongestSeconds, sampleRate);
        slice_.assign(static_cast<size_t>(std::ceil(kLongestSeconds * sampleRate)), {});
        length_ = 1;
    }
    double rate() const noexcept { return rate_; }
    void reset() noexcept { history_.reset(); }
    void listen(Stereo in) noexcept { history_.push(in); }

    void start(double frames) noexcept
    {
        length_ = std::clamp<int64_t>(std::llround(frames), 16, static_cast<int64_t>(slice_.size()));
        const int64_t from = history_.written() - length_;
        for (int64_t k = 0; k < length_; ++k) slice_[static_cast<size_t>(k)] = history_.at(from + k);
        age_ = 0;
    }
    Stereo next(bool backwards) noexcept
    {
        const int64_t k = age_ % length_;
        ++age_;
        const double fade = std::max(1.0, std::min(kFadeSeconds * rate_, static_cast<double>(length_) / 4.0));
        const double edge = std::min(static_cast<double>(k) + 1.0, static_cast<double>(length_ - k));
        const auto g = static_cast<float>(std::min(1.0, edge / fade));
        const Stereo s = slice_[static_cast<size_t>(backwards ? length_ - 1 - k : k)];
        return {s.l * g, s.r * g};
    }

private:
    double rate_ = 48000.0;
    History history_;
    std::vector<Stereo> slice_;
    int64_t length_ = 1;
    int64_t age_ = 0;  // frames since the press
};

}  // namespace sinter::dsp
