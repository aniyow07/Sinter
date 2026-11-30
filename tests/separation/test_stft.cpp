// Stft against a direct DFT, and forward -> inverse round trips.

#include "separation/stft.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <random>

using namespace sinter::separation;

namespace {

std::vector<float> noise(size_t n, unsigned seed)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> dist(0.0f, 0.3f);
    std::vector<float> x(n);
    for (float& v : x) v = dist(rng);
    return x;
}

}  // namespace

TEST_CASE("reflectPad mirrors without repeating the edge, like numpy")
{
    const std::vector<float> x{1, 2, 3, 4, 5};
    std::vector<float> out;
    reflectPad(x, 2, 3, out);
    CHECK(out == std::vector<float>{3, 2, 1, 2, 3, 4, 5, 4, 3, 2});
}

TEST_CASE("Stft::forward matches a direct DFT of the padded, windowed frame")
{
    const int nfft = 64, hop = 16;
    const auto x = noise(300, 1);
    for (bool normalized : {false, true}) {
        Stft stft(nfft, hop, normalized);
        const int frames = stft.frames(static_cast<int64_t>(x.size()));
        CHECK(frames == 1 + 300 / 16);
        std::vector<Complex> z(static_cast<size_t>(stft.bins()) * frames);
        stft.forward(x, z);

        std::vector<float> padded;
        reflectPad(x, nfft / 2, nfft / 2, padded);
        double maxError = 0.0;
        for (int f : {0, 5, frames - 1})
            for (int b = 0; b < stft.bins(); ++b) {
                std::complex<double> sum = 0.0;
                for (int i = 0; i < nfft; ++i) {
                    const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / nfft);
                    sum += padded[static_cast<size_t>(f * hop + i)] * w *
                           std::polar(1.0, -2.0 * std::numbers::pi * b * i / nfft);
                }
                if (normalized) sum /= std::sqrt(static_cast<double>(nfft));
                const auto got = z[static_cast<size_t>(b) * frames + f];
                maxError = std::max(maxError, std::abs(std::complex<double>(got.real(), got.imag()) - sum));
            }
        CHECK(maxError < 1e-4);
    }
}

TEST_CASE("Stft::inverse undoes forward")
{
    for (bool normalized : {false, true}) {
        Stft stft(2048, 441, normalized);
        const auto x = noise(44100, 2);
        const int frames = stft.frames(static_cast<int64_t>(x.size()));
        std::vector<Complex> z(static_cast<size_t>(stft.bins()) * frames);
        stft.forward(x, z);
        std::vector<float> y(x.size());
        stft.inverse(z, frames, y);
        double maxError = 0.0;
        for (size_t i = 0; i < x.size(); ++i) maxError = std::max(maxError, static_cast<double>(std::abs(x[i] - y[i])));
        CHECK(maxError < 1e-5);
    }
}
