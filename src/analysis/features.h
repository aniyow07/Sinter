#pragma once

// Stem features for the library map and suggestions (docs/DESIGN.md, Analysis pipeline 8).
//
// A stem is measured once into frames: every 0.5 s, its power (mean square, channels averaged)
// in 8 frequency bands. Any time range (a section, or the whole song) is summarized from the
// frames when needed, so moving a section boundary or Beat 1 by hand never makes them stale.
// The song's tempo and key come from its beats and key, not from here.
// Allocates: background threads only (summarize() is cheap enough for the UI thread).

#include <array>
#include <span>
#include <string>
#include <vector>

namespace sinter::analysis {

inline constexpr int kFeatureBands = 8;
// Band edges in Hz: sub, bass, low mids, mids, upper mids, presence, brilliance, air (to Nyquist).
inline constexpr std::array<double, kFeatureBands> kFeatureBandStarts = {0.0,    60.0,   150.0,  400.0,
                                                                          1000.0, 2500.0, 6000.0, 12000.0};
inline constexpr double kFeatureHopSeconds = 0.5;
// Stored features with another version are measured again.
inline constexpr const char* kFeatureVersion = "features-1 (8 bands, 0.5 s)";

struct FeatureFrames {
    float hopSeconds = static_cast<float>(kFeatureHopSeconds);
    std::vector<float> power;  // frame-major: power[frame * kFeatureBands + band]
    std::string version;

    int frames() const { return static_cast<int>(power.size() / kFeatureBands); }
};

// One stem over a time range.
struct FeatureSummary {
    static constexpr double kSilentEnergyDb = -200.0;

    double energyDb = kSilentEnergyDb;           // mean power of the range in dB (0 dB: full-scale square wave)
    std::array<float, kFeatureBands> balance{};  // each band's share of that power (sums to 1; all 0 if silent)
    bool silent() const { return energyDb <= kSilentEnergyDb; }
};

// Measures `channels` (same length each, any count) at `sampleRate`. Version: kFeatureVersion.
FeatureFrames measureFeatures(std::span<const std::vector<float>> channels, double sampleRate);

// The frames whose middle lies in [start, end) seconds, as played with `gain` (the stem's file gain).
// A range shorter than a frame takes the frame it falls in.
FeatureSummary summarize(const FeatureFrames& frames, double start, double end, float gain = 1.0f);

}  // namespace sinter::analysis
