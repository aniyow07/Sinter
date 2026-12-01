#pragma once

// Integrated loudness (LUFS) per ITU-R BS.1770-4: how loud music sounds, not how high its
// peaks are. K-weighting (a high shelf like the head, a high-pass for rumble), mean square
// over 400 ms blocks (75% overlap), then two gates: blocks under -70 LUFS are dropped, then
// blocks more than 10 LU under the average of the rest. Used to even out stems from different
// songs. Allocates; background threads only.

#include <optional>
#include <span>
#include <vector>

namespace sinter::dsp {

// Loudness of `channels` (each a channel, same length; front channels, weight 1 each) in LUFS.
// nullopt if every block is gated out (silence, or under 400 ms).
std::optional<double> integratedLoudness(std::span<const std::vector<float>> channels, double sampleRate);

// Loudness matching: the gain that brings a part measured at `lufs` to `targetLufs`.
// Boosts are capped at `maxBoostDb` (a quiet stem is mostly noise and bleed); parts quieter
// than `silentBelowLufs` (the vocals of an instrumental) are left alone. Cuts are not capped.
inline constexpr double kMatchTargetLufs = -16.0;  // three parts together land near -11 LUFS
float matchGain(double lufs, double targetLufs = kMatchTargetLufs, double maxBoostDb = 12.0,
                double silentBelowLufs = -50.0);

}  // namespace sinter::dsp
