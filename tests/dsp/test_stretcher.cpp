// Stretcher (Signalsmith Stretch): pitch shift, time stretch and the 44.1 -> 48 kHz rate change,
// measured on sine tones.

#include "dsp/stretcher.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace sinter::dsp;

namespace {

std::vector<float> sine(double freq, double rate, int frames)
{
    std::vector<float> x(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i)
        x[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * freq * i / rate));
    return x;
}

// Frequency from rising zero crossings (with interpolation) in [from, to).
double frequency(const std::vector<float>& x, double rate, size_t from, size_t to)
{
    double first = -1.0, last = -1.0;
    int crossings = 0;
    for (size_t i = from + 1; i < to; ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            const double t = static_cast<double>(i - 1) + x[i - 1] / (x[i - 1] - x[i]);
            if (first < 0.0) first = t;
            else ++crossings;
            last = t;
        }
    return crossings > 0 ? crossings * rate / (last - first) : 0.0;
}

// Runs the stretcher over the whole input in blocks: out has round(in * ratio) frames.
std::vector<float> run(Stretcher& s, const std::vector<float>& in, double ratio, int block = 512)
{
    const auto outFrames = static_cast<size_t>(std::llround(static_cast<double>(in.size()) * ratio));
    std::vector<float> out(outFrames);
    size_t inPos = 0, outPos = 0;
    while (outPos < outFrames) {
        const int outN = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), outFrames - outPos));
        const auto inEnd = std::min(in.size(), static_cast<size_t>(std::llround(static_cast<double>(outPos + static_cast<size_t>(outN)) / ratio)));
        const int inN = static_cast<int>(inEnd - inPos);
        const float* inPtr[] = {in.data() + inPos};
        float* outPtr[] = {out.data() + outPos};
        s.process(inPtr, inN, outPtr, outN);
        inPos = inEnd;
        outPos += static_cast<size_t>(outN);
    }
    return out;
}

}  // namespace

TEST_CASE("Stretcher: +2 semitones turns 440 Hz into 494 Hz, same length")
{
    Stretcher s;
    s.configure(1, 44100.0);
    s.setTransposeSemitones(2.0);
    const auto in = sine(440.0, 44100.0, 44100 * 2);
    const auto out = run(s, in, 1.0);
    CHECK(frequency(out, 44100.0, 30000, 80000) == doctest::Approx(440.0 * std::pow(2.0, 2.0 / 12.0)).epsilon(0.003));
}

TEST_CASE("Stretcher: 10% longer keeps the pitch")
{
    Stretcher s;
    s.configure(1, 44100.0);
    const auto in = sine(440.0, 44100.0, 44100 * 2);
    const auto out = run(s, in, 1.1);
    CHECK(out.size() == 97020);
    CHECK(frequency(out, 44100.0, 30000, 90000) == doctest::Approx(440.0).epsilon(0.003));
}

TEST_CASE("Stretcher: 44.1 kHz audio played at 48 kHz keeps its pitch with rateChangeSemitones")
{
    CHECK(rateChangeSemitones(48000.0, 48000.0) == 0.0);
    CHECK(rateChangeSemitones(44100.0, 48000.0) == doctest::Approx(-1.4669).epsilon(0.001));

    Stretcher s;
    s.configure(1, 44100.0);
    s.setTransposeSemitones(rateChangeSemitones(44100.0, 48000.0));
    const auto in = sine(440.0, 44100.0, 44100 * 2);
    const auto out = run(s, in, 48000.0 / 44100.0);  // same duration at 48 kHz
    CHECK(frequency(out, 48000.0, 30000, 90000) == doctest::Approx(440.0).epsilon(0.003));
}
