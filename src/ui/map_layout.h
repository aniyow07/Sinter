#pragma once

// Library map layout (docs/DESIGN.md, Features 3): where a song sits and what colour it is.
//   across  tempo folded into one octave (80..160 BPM), so half and double time sit together,
//           as the tempo lock treats them; on a log scale, so equal steps are equal stretches
//   down    the key's place on the circle of fifths, relative keys on one row (A minor = C major)
//   colour  the song's energy, quiet blue to loud red, scaled to the library's range
// Pure functions: no ImGui here.

#include <array>
#include <string>

namespace sinter::ui {

inline constexpr double kMapLowBpm = 80.0;  // the octave the map shows: [80, 160)
inline constexpr int kMapRows = 12;

// `bpm` doubled or halved into [kMapLowBpm, 2 * kMapLowBpm); 0 for no tempo.
double foldedBpm(double bpm);

// 0..1 across the map for `bpm` (log scale: 80 -> 0, 113 -> 0.5, 160 -> 1).
double tempoX(double bpm);

// Row 0..11 for a key class (tonic * 2 + minor): C/Am 0, G/Em 1, D/Bm 2, ... F/Dm 11.
int fifthsRow(int key);

// "C / Am" for row 0, and so on.
std::string rowLabel(int row);

// 0..1 for `energyDb` within [lowDb, highDb] (0.5 when the range is under 1 dB).
double energyShade(double energyDb, double lowDb, double highDb);

// RGB 0..1 for a shade: 0 blue, 1 red.
std::array<float, 3> energyColor(double shade);

}  // namespace sinter::ui
