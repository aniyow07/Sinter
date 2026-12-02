#pragma once

// VisualState: turns what the mixer is playing (the heard beat, each slot's level) into the
// few numbers the visuals shader draws from, once per frame. Pure and unit tested; the GPU
// side is ui/visuals.h. UI thread only.
//
// The shader gets one VisualParams block (layout matches `cbuffer Params` in
// shaders/visuals.hlsl: keep both in step).

#include <array>
#include <cstdint>

namespace sinter::ui {

inline constexpr int kVisualSlots = 8;

struct VisualInput {  // one frame, gathered by the app
    bool playing = false;
    double beat = 0.0;     // master beat being heard (BeatClock::heardBeat)
    int beatsPerBar = 4;
    std::array<float, kVisualSlots> levels{};  // linear peak of each slot since the last frame
    std::array<bool, kVisualSlots> used{};     // shown in the mixer
    std::array<std::array<float, 3>, kVisualSlots> colours{};  // RGB 0..1 (by role)
};

struct alignas(16) VisualParams {  // = cbuffer Params (16-byte rows)
    float width = 0.0f, height = 0.0f, time = 0.0f, beatPulse = 0.0f;
    float barPulse = 0.0f, beatPhase = 0.0f, playing = 0.0f, bandCount = 0.0f;
    std::array<std::array<float, 4>, kVisualSlots> bands{};    // x centre 0..1, half width, level 0..1, on
    std::array<std::array<float, 4>, kVisualSlots> colours{};  // RGB, unused
};
static_assert(sizeof(VisualParams) == 32 + 2 * 16 * kVisualSlots);

// Brightness of the beat flash at `phase` (0 on the beat, 1 just before the next): 1 then
// falling fast, gone well before the next beat so beats read as separate hits.
float beatPulse(double phase) noexcept;
// A linear peak as 0..1 on a -48..0 dBFS scale.
float levelToUnit(float peak) noexcept;

class VisualState {
public:
    static constexpr float kReleasePerSecond = 0.9f;  // bands fall this much of full height per second

    // `dt` in seconds since the last frame, `time` in seconds (for slow drift).
    void update(const VisualInput& in, float dt, float time) noexcept;
    void setSize(float width, float height) noexcept { params_.width = width; params_.height = height; }  // pixels
    const VisualParams& params() const noexcept { return params_; }

private:
    VisualParams params_;
    std::array<float, kVisualSlots> shown_{};  // band heights: jump up, fall slowly
};

}  // namespace sinter::ui
