#pragma once

// EchoOut: a part that is cut off rings out. At the cut it catches the last half beat it played
// and repeats it every half beat, quieter and duller each time, gone within `ringFrames`.
// For a vocal that is switched: its last word echoes away while the new one comes in clean.
// prepare() allocates; listen(), cut() and add() do not (worker thread).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sinter::dsp {

class EchoOut {
public:
    static constexpr double kBeats = 0.5;          // what is caught, and the time between repeats
    static constexpr double kLongestSeconds = 1.0;  // the longest slice (half a beat at 30 BPM)
    static constexpr float kFirst = 0.7f;           // the first repeat
    static constexpr float kDecay = 0.6f;           // each further repeat
    static constexpr double kEdgeSeconds = 0.005;   // fades at the slice's ends: no clicks

    void prepare(double sampleRate)
    {
        const auto frames = static_cast<size_t>(std::ceil(kLongestSeconds * sampleRate));
        if (sampleRate != rate_ || historyLeft_.size() != frames) {
            rate_ = sampleRate;
            for (auto* v : {&historyLeft_, &historyRight_, &sliceLeft_, &sliceRight_}) v->assign(frames, 0.0f);
        }
        reset();
    }

    void reset() noexcept
    {
        std::fill(historyLeft_.begin(), historyLeft_.end(), 0.0f);
        std::fill(historyRight_.begin(), historyRight_.end(), 0.0f);
        written_ = 0;
        left_ = 0;
    }

    // What the part plays, up to the cut.
    void listen(const float* left, const float* right, int frames) noexcept
    {
        const auto size = static_cast<int64_t>(historyLeft_.size());
        if (size == 0) return;
        for (int f = 0; f < frames; ++f, ++written_) {
            const auto at = static_cast<size_t>(written_ % size);
            historyLeft_[at] = left[f];
            historyRight_[at] = right[f];
        }
    }

    // Catches the last half beat heard; it rings out over the next `ringFrames`.
    void cut(double framesPerBeat, double ringFrames) noexcept
    {
        const auto size = static_cast<int64_t>(historyLeft_.size());
        if (size == 0) return;
        length_ = std::clamp<int64_t>(std::llround(kBeats * framesPerBeat), 64, size);
        length_ = std::min(length_, std::max<int64_t>(written_, 1));  // not more than was heard
        const int64_t from = written_ - length_;
        for (int64_t k = 0; k < length_; ++k) {
            const auto at = static_cast<size_t>(((from + k) % size + size) % size);
            sliceLeft_[static_cast<size_t>(k)] = historyLeft_[at];
            sliceRight_[static_cast<size_t>(k)] = historyRight_[at];
        }
        total_ = std::max<int64_t>(length_, std::llround(ringFrames));
        left_ = total_;
        age_ = 0;
        lowLeft_ = lowRight_ = 0.0f;
    }

    // Adds the repeats.
    void add(float* left, float* right, int frames) noexcept
    {
        const double edge = std::max(1.0, kEdgeSeconds * rate_);
        for (int f = 0; f < frames && left_ > 0; ++f, ++age_, --left_) {
            const int64_t k = age_ % length_, repeat = age_ / length_;
            const double ends = std::min(static_cast<double>(k) + 1.0, static_cast<double>(length_ - k));
            const double tail = static_cast<double>(left_) / static_cast<double>(total_);  // 1 -> 0 over the ring
            const auto g = static_cast<float>(std::min(1.0, ends / edge) * std::min(1.0, 3.0 * tail)) * kFirst *
                           std::pow(kDecay, static_cast<float>(repeat));
            const float open = std::max(0.15f, 0.8f - 0.15f * static_cast<float>(repeat));  // duller each time
            lowLeft_ += open * (sliceLeft_[static_cast<size_t>(k)] - lowLeft_);
            lowRight_ += open * (sliceRight_[static_cast<size_t>(k)] - lowRight_);
            left[f] += lowLeft_ * g;
            right[f] += lowRight_ * g;
        }
    }

    bool ringing() const noexcept { return left_ > 0; }

private:
    double rate_ = 0.0;
    std::vector<float> historyLeft_, historyRight_, sliceLeft_, sliceRight_;
    int64_t written_ = 0;
    int64_t length_ = 1, total_ = 1, age_ = 0, left_ = 0;
    float lowLeft_ = 0.0f, lowRight_ = 0.0f;
};

}  // namespace sinter::dsp
