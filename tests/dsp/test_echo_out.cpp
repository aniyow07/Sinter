// EchoOut: the last half beat before a cut repeats, quieter each time, and is gone after the ring.

#include "dsp/echo_out.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <vector>

using sinter::dsp::EchoOut;

namespace {

float peak(const std::vector<float>& x, size_t from, size_t to)
{
    float p = 0.0f;
    for (size_t i = from; i < to && i < x.size(); ++i) p = std::max(p, std::abs(x[i]));
    return p;
}

}  // namespace

TEST_CASE("echo out: repeats every half beat, each quieter, silent after the ring")
{
    constexpr double rate = 48000.0, framesPerBeat = 24000.0;  // 120 BPM
    EchoOut echo;
    echo.prepare(rate);
    std::vector<float> tone(48000);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 440.0 * i / rate));
    echo.listen(tone.data(), tone.data(), static_cast<int>(tone.size()));
    echo.cut(framesPerBeat, 4.0 * framesPerBeat);  // rings for one bar

    std::vector<float> left(5 * 24000, 0.0f), right(left.size(), 0.0f);
    for (size_t at = 0; at < left.size(); at += 512)  // in blocks, like the worker
        echo.add(left.data() + at, right.data() + at, static_cast<int>(std::min<size_t>(512, left.size() - at)));

    const size_t half = 12000;
    const float first = peak(left, 0, half), second = peak(left, half, 2 * half), fourth = peak(left, 3 * half, 4 * half);
    CHECK(first > 0.2f);
    CHECK(first < 0.5f);       // quieter than what was caught
    CHECK(second < first);
    CHECK(fourth < second);
    CHECK(peak(left, 4 * 24000, left.size()) == 0.0f);  // gone after the bar
    CHECK_FALSE(echo.ringing());
    CHECK(left == right);
}

TEST_CASE("echo out: no cut, nothing added")
{
    EchoOut echo;
    echo.prepare(44100.0);
    std::vector<float> x(1024, 0.25f), out(1024, 0.0f);
    echo.listen(x.data(), x.data(), 1024);
    echo.add(out.data(), out.data(), 1024);
    CHECK(peak(out, 0, out.size()) == 0.0f);
}
