#include "ui/map_layout.h"

#include <algorithm>
#include <cmath>

namespace sinter::ui {

double foldedBpm(double bpm)
{
    if (!(bpm > 0.0) || !std::isfinite(bpm)) return 0.0;
    while (bpm < kMapLowBpm) bpm *= 2.0;
    while (bpm >= 2.0 * kMapLowBpm) bpm *= 0.5;
    return bpm;
}

double tempoX(double bpm)
{
    const double folded = foldedBpm(bpm);
    return folded > 0.0 ? std::log2(folded / kMapLowBpm) : 0.0;
}

int fifthsRow(int key)
{
    const int majorTonic = (key / 2 + (key % 2 != 0 ? 3 : 0)) % 12;  // relative major
    return majorTonic * 7 % 12;                                       // 7 semitones per fifth
}

std::string rowLabel(int row)
{
    static const char* const majors[] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    const int majorTonic = ((row % 12 + 12) % 12) * 7 % 12;  // 7 * 7 = 49 = 1 (mod 12): its own inverse
    const int minorTonic = (majorTonic + 9) % 12;
    return std::string(majors[majorTonic]) + " / " + majors[minorTonic] + "m";
}

double energyShade(double energyDb, double lowDb, double highDb)
{
    if (!(highDb - lowDb >= 1.0)) return 0.5;
    return std::clamp((energyDb - lowDb) / (highDb - lowDb), 0.0, 1.0);
}

std::array<float, 3> energyColor(double shade)
{
    const auto t = static_cast<float>(std::clamp(shade, 0.0, 1.0));
    const std::array<float, 3> calm{0.30f, 0.55f, 1.00f}, loud{1.00f, 0.30f, 0.25f};
    return {calm[0] + t * (loud[0] - calm[0]), calm[1] + t * (loud[1] - calm[1]), calm[2] + t * (loud[2] - calm[2])};
}

}  // namespace sinter::ui
