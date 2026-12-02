#pragma once

// wienerShare: splits one stem among several parts, using other estimates of those parts as
// soft masks (a Wiener filter, as demucs and Open-Unmix use to refine stems).
//
// For each STFT bin, part k gets the share |E_k|^2 / sum_j |E_j|^2 of the source, where E_k is
// the estimate of part k. The masks add up to 1, so the parts add up to the source exactly
// (to float rounding): nothing is lost or counted twice, and a part can only hold what the
// source holds. Bins where every estimate is silent go to the first part.
//
// Used by the 6-stem split: htdemucs_ft's "other" is shared among other, guitar and piano by
// htdemucs_6s's estimates of those three (docs/DESIGN.md, Analysis step 2).
//
// STFT: 4096 points, hop 1024, Hann; the song is done in ~6 s blocks with 4096 samples of
// margin on each side, so memory stays small and the result equals one whole-song transform.
// Background threads only (allocates).

#include "separation/planar.h"

#include <span>
#include <vector>

namespace sinter::separation {

// `estimates[k]` and `source` have the same channels and length. Returns one Planar per estimate.
// False if `progress` stopped it.
bool wienerShare(const Planar& source, std::span<const Planar* const> estimates, std::vector<Planar>& parts,
                 const Progress& progress = {});

}  // namespace sinter::separation
