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
        length_ = next_ = kept_ = 1;
    }
    double rate() const noexcept { return rate_; }
    void reset() noexcept { history_.reset(); }
    void listen(Stereo in) noexcept { history_.push(in); }

    void start(double frames) noexcept { start(frames, frames); }
    // Keeps `most` frames of the past, so the slice can be made that long later.
    void start(double frames, double most) noexcept
    {
        kept_ = clamped(std::max(frames, most));
        length_ = next_ = clamped(frames);
        const int64_t from = history_.written() - kept_;
        for (int64_t k = 0; k < kept_; ++k) slice_[static_cast<size_t>(k)] = history_.at(from + k);
        age_ = 0;
    }
    void resize(double frames) noexcept { next_ = std::min(kept_, clamped(frames)); }  // from the next repeat on
    Stereo next(bool backwards) noexcept
    {
        if (age_ >= length_) {
            age_ = 0;
            length_ = next_;
        }
        const int64_t k = age_++;
        const double fade = std::max(1.0, std::min(kFadeSeconds * rate_, static_cast<double>(length_) / 4.0));
        const double edge = std::min(static_cast<double>(k) + 1.0, static_cast<double>(length_ - k));
        const auto g = static_cast<float>(std::min(1.0, edge / fade));
        const Stereo s = slice_[static_cast<size_t>(kept_ - length_ + (backwards ? length_ - 1 - k : k))];
        return {s.l * g, s.r * g};
    }

private:
    int64_t clamped(double frames) const noexcept
    {
        return std::clamp<int64_t>(std::llround(frames), 16, static_cast<int64_t>(slice_.size()));
    }
    double rate_ = 48000.0;
    History history_;
    std::vector<Stereo> slice_;
    int64_t length_ = 1, next_ = 1, kept_ = 1;
    int64_t age_ = 0;  // frames into the repeat
};

}  // namespace sinter::dsp
