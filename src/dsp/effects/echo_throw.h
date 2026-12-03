#pragma once

// EchoThrow: catches the last half beat before the press and lets it ring out, every half beat
// quieter and duller, while the music goes on. Plays on after the release.

#include "dsp/effects/history.h"

#include <array>
#include <vector>

namespace sinter::dsp {

class EchoThrow final : public Effect {
public:
    static constexpr double kBeats = 0.5;
    static constexpr double kLongestSeconds = 1.0;
    static constexpr float kDecay = 0.68f;
    static constexpr int kRepeats = 14;
    static constexpr double kFadeSeconds = 0.005;

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        history_.prepare(kLongestSeconds, sampleRate);
        for (auto& v : voices_) v.slice.assign(static_cast<size_t>(std::ceil(kLongestSeconds * sampleRate)), {});
        reset();
    }
    void reset() noexcept override
    {
        history_.reset();
        for (auto& v : voices_) v.left = 0;
    }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime& t) noexcept override
    {
        for (auto& v : voices_) v.ending = true;  // an earlier throw makes room
        now_ = 1 - now_;
        auto& v = voices_[now_];
        v.length = std::clamp<int64_t>(std::llround(kBeats * t.framesPerBeat), 64, static_cast<int64_t>(v.slice.size()));
        const int64_t from = history_.written() - v.length;
        for (int64_t k = 0; k < v.length; ++k) v.slice[static_cast<size_t>(k)] = history_.at(from + k);
        v.left = kRepeats * v.length;
        v.age = 0;
        v.level = 1.0f;
        v.gain = kDecay;
        v.low = {};
        v.ending = false;
    }
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        Stereo out;
        for (auto& v : voices_) {
            if (v.left <= 0) continue;
            const int64_t k = v.age % v.length;
            if (k == 0 && v.age > 0) v.gain *= kDecay;
            const double fade = std::max(1.0, kFadeSeconds * rate_);
            const double edge = std::min(static_cast<double>(k) + 1.0, static_cast<double>(v.length - k));
            const auto g = static_cast<float>(std::min(1.0, edge / fade)) * v.gain * v.level * t.amount;
            const Stereo s = v.slice[static_cast<size_t>(k)];
            const float open = std::max(0.2f, 1.0f - 0.07f * static_cast<float>(v.age / v.length));  // duller each time
            v.low.l += open * (s.l - v.low.l);
            v.low.r += open * (s.r - v.low.r);
            out.l += v.low.l * g;
            out.r += v.low.r * g;
            ++v.age;
            --v.left;
            if (v.ending) {
                v.level -= static_cast<float>(1.0 / (0.010 * rate_));
                if (v.level <= 0.0f) v.left = 0;
            }
        }
        return out;
    }
    bool usesAmount() const noexcept override { return true; }
    bool hasTail() const noexcept override { return true; }
    bool ringing() const noexcept override { return voices_[0].left > 0 || voices_[1].left > 0; }

private:
    struct Voice {
        std::vector<Stereo> slice;
        int64_t length = 1, age = 0, left = 0;
        float gain = 0.0f, level = 1.0f;
        Stereo low;
        bool ending = false;
    };
    double rate_ = 48000.0;
    History history_;
    std::array<Voice, 2> voices_;
    size_t now_ = 0;
};

}  // namespace sinter::dsp
