#include "dsp/loudness.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sinter::dsp {

namespace {

struct Biquad {
    double b0, b1, b2, a1, a2;
    double s1 = 0.0, s2 = 0.0;
    double process(double x)
    {
        const double y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        return y;
    }
};

// The two K-weighting stages, designed for any rate (the BS.1770 48 kHz coefficients come out
// of the same formulas; constants as in libebur128).
Biquad highShelf(double rate)
{
    const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
    const double k = std::tan(std::numbers::pi * f0 / rate);
    const double vh = std::pow(10.0, gainDb / 20.0);
    const double vb = std::pow(vh, 0.4996667741545416);
    const double a0 = 1.0 + k / q + k * k;
    return {(vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
            2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
}

Biquad highPass(double rate)
{
    const double f0 = 38.13547087602444, q = 0.5003270373238773;
    const double k = std::tan(std::numbers::pi * f0 / rate);
    const double a0 = 1.0 + k / q + k * k;
    return {1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
}

double toLufs(double meanSquare) { return -0.691 + 10.0 * std::log10(meanSquare); }

}  // namespace

std::optional<double> integratedLoudness(std::span<const std::vector<float>> channels, double sampleRate)
{
    if (channels.empty() || sampleRate <= 0.0) return std::nullopt;
    const size_t length = channels.front().size();
    const auto step = static_cast<size_t>(std::lround(0.1 * sampleRate));  // 100 ms
    const size_t block = 4 * step;                                          // 400 ms
    if (length < block) return std::nullopt;

    // Sum of K-weighted squares per 100 ms step, over all channels.
    const size_t steps = length / step;
    std::vector<double> energy(steps, 0.0);
    for (const auto& channel : channels) {
        Biquad shelf = highShelf(sampleRate), pass = highPass(sampleRate);
        for (size_t i = 0; i < steps * step; ++i) {
            const double y = pass.process(shelf.process(channel[i]));
            energy[i / step] += y * y;
        }
    }
    // Mean square of each 400 ms block (4 steps), every 100 ms.
    std::vector<double> blocks;
    for (size_t i = 0; i + 4 <= steps; ++i)
        blocks.push_back((energy[i] + energy[i + 1] + energy[i + 2] + energy[i + 3]) / static_cast<double>(block));

    auto gatedMean = [&](double threshold) -> std::optional<double> {
        double sum = 0.0;
        size_t n = 0;
        for (const double z : blocks)
            if (z > 0.0 && toLufs(z) > threshold) {
                sum += z;
                ++n;
            }
        if (n == 0) return std::nullopt;
        return sum / static_cast<double>(n);
    };
    const auto absolute = gatedMean(-70.0);
    if (!absolute) return std::nullopt;
    const auto relative = gatedMean(toLufs(*absolute) - 10.0);
    return relative ? std::optional<double>(toLufs(*relative)) : std::nullopt;
}

float matchGain(double lufs, double targetLufs, double maxBoostDb, double silentBelowLufs)
{
    if (!(lufs >= silentBelowLufs)) return 1.0f;
    const double db = std::min(targetLufs - lufs, maxBoostDb);
    return static_cast<float>(std::pow(10.0, db / 20.0));
}

}  // namespace sinter::dsp
