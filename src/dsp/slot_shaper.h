#pragma once

// SlotShaper: what makes room between parts that play together, on one slot (audio thread).
//   thin  - takes the lows away (12 dB/octave below kThinHz), so another part keeps them
//   move  - comes in or goes out over some bars: by its volume, or with a filter that opens or closes
//   turns - heard only every `count`th run of `bars` bars; the change ends exactly on the bar line
// Both fade; off, the audio passes through bit for bit.

#include "dsp/effects/svf.h"
#include "dsp/linear_ramp.h"

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <numbers>

namespace sinter::dsp {

struct Turn {
    int bars = 0;  // 0: always heard
    int index = 0;
    int count = 1;
    bool operator==(const Turn&) const = default;

    bool heard(double beat, int beatsPerBar) const noexcept
    {
        if (bars <= 0 || count <= 1) return true;
        const auto run = static_cast<std::int64_t>(std::floor(beat / (bars * beatsPerBar)));
        return ((run % count) + count) % count == index;
    }
};

struct Move {
    enum class Kind : std::uint8_t { None, In, Out };
    Kind kind = Kind::None;  // In: silent before `start`; Out: silent after `end`
    bool sweep = false;
    double start = 0.0, end = 1.0;  // master beats
};

class SlotShaper {
public:
    static constexpr double kThinHz = 320.0;
    static constexpr double kFadeSeconds = 0.010;

    void prepare(double sampleRate) noexcept
    {
        svf_.prepare(sampleRate);
        thin_.prepare(sampleRate, 0.030);
        moveSvf_.prepare(sampleRate);
        move_.prepare(sampleRate, kFadeSeconds);
        turn_.prepare(sampleRate, kFadeSeconds);
        fadeFrames_ = kFadeSeconds * sampleRate;
        reset(false);
    }

    void reset(bool thin) noexcept
    {
        svf_.reset();
        thin_.reset(thin ? 1.0f : 0.0f);
        turn_.reset(1.0f);
        moveSvf_.reset();
        move_.reset(1.0f);
    }

    // Before process(), on the same frames.
    void move(float* left, float* right, int frames, const Move& m, double beat, double beatsPerFrame) noexcept
    {
        if (m.kind == Move::Kind::None && move_.isSettled() && move_.current() == 1.0f) {
            moveSvf_.reset();
            return;
        }
        const bool in = m.kind == Move::Kind::In;
        for (int f = 0; f < frames; ++f) {
            const double length = std::max(1e-6, m.end - m.start);
            const double at = m.kind == Move::Kind::None ? 1.0 : std::clamp((beat + f * beatsPerFrame - m.start) / length, 0.0, 1.0);
            double gain = 1.0;
            if (m.kind != Move::Kind::None && m.sweep) {
                gain = in ? std::min(1.0, at / 0.15) : std::min(1.0, (1.0 - at) / 0.25);
                const double hz = in ? 200.0 * std::pow(100.0, at) : 20.0 * std::pow(200.0, at);
                const Stereo s = moveSvf_.process({left[f], right[f]}, hz, in ? Svf::Type::LowPass : Svf::Type::HighPass);
                left[f] = s.l;
                right[f] = s.r;
            } else if (m.kind != Move::Kind::None) {  // together as loud as one
                gain = std::sin(0.5 * std::numbers::pi * (in ? at : 1.0 - at));
            }
            move_.setTarget(static_cast<float>(gain));
            const float g = move_.next();
            left[f] *= g;
            right[f] *= g;
        }
    }

    // `beat`: the master beat of the first frame.
    void process(float* left, float* right, int frames, bool thin, Turn turn, double beat, double beatsPerFrame, int beatsPerBar) noexcept
    {
        thin_.setTarget(thin ? 1.0f : 0.0f);
        if (!thin && thin_.isSettled()) {
            svf_.reset();
        } else {
            for (int f = 0; f < frames; ++f) {
                const float wet = thin_.next();
                const Stereo high = svf_.process({left[f], right[f]}, kThinHz, Svf::Type::HighPass);
                left[f] += (high.l - left[f]) * wet;
                right[f] += (high.r - right[f]) * wet;
            }
        }
        if (turn.bars <= 0 && turn_.isSettled() && turn_.current() == 1.0f) return;
        for (int f = 0; f < frames; ++f) {
            turn_.setTarget(turn.heard(beat + (f + fadeFrames_) * beatsPerFrame, beatsPerBar) ? 1.0f : 0.0f);
            const float gain = turn_.next();
            left[f] *= gain;
            right[f] *= gain;
        }
    }

private:
    Svf svf_, moveSvf_;
    LinearRamp thin_, turn_, move_;
    double fadeFrames_ = 480.0;
};

}  // namespace sinter::dsp
