#include "dsp/linear_ramp.h"

#include <doctest/doctest.h>

using sinter::dsp::LinearRamp;

TEST_CASE("LinearRamp reaches the target in the configured time")
{
    LinearRamp ramp;
    ramp.prepare(48000.0, 0.010); // 480 samples for 0 -> 1
    ramp.reset(0.0f);
    ramp.setTarget(1.0f);

    int samples = 0;
    while (!ramp.isSettled() && samples < 10000) { ramp.next(); ++samples; }
    CHECK(samples == doctest::Approx(480).epsilon(0.01));
    CHECK(ramp.current() == 1.0f);
}

TEST_CASE("LinearRamp never jumps more than one step per sample")
{
    LinearRamp ramp;
    ramp.prepare(48000.0, 0.010);
    ramp.reset(1.0f);
    ramp.setTarget(0.0f);

    float previous = ramp.current();
    float biggestJump = 0.0f;
    for (int i = 0; i < 1000; ++i) {
        const float v = ramp.next();
        biggestJump = std::max(biggestJump, previous - v);
        previous = v;
    }
    CHECK(biggestJump <= 1.0f / 480.0f + 1e-6f);
    CHECK(ramp.current() == 0.0f);
}

TEST_CASE("LinearRamp follows a changed target mid-ramp")
{
    LinearRamp ramp;
    ramp.prepare(1000.0, 0.010); // 10 samples for 0 -> 1
    ramp.reset(0.0f);
    ramp.setTarget(1.0f);
    for (int i = 0; i < 5; ++i) ramp.next();
    CHECK(ramp.current() == doctest::Approx(0.5f));
    ramp.setTarget(0.0f);
    for (int i = 0; i < 5; ++i) ramp.next();
    CHECK(ramp.current() == doctest::Approx(0.0f));
}
