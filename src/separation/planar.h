#pragma once

// Types shared by the separation code.

#include <functional>
#include <vector>

namespace sinter::separation {

// Audio as one float vector per channel, all the same length (like AudioData::channels).
using Planar = std::vector<std::vector<float>>;

// Called after each chunk with (chunks done, chunks in total). Return false to stop early.
using Progress = std::function<bool(int done, int total)>;

}  // namespace sinter::separation
