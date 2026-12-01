// Library map layout: tempo folding, circle-of-fifths rows, energy colours.

#include "ui/map_layout.h"

#include <doctest/doctest.h>

using namespace sinter::ui;

TEST_CASE("map: half and double time fold onto the same place")
{
    CHECK(foldedBpm(140.0) == doctest::Approx(140.0));
    CHECK(foldedBpm(70.0) == doctest::Approx(140.0));
    CHECK(foldedBpm(280.0) == doctest::Approx(140.0));
    CHECK(foldedBpm(160.0) == doctest::Approx(80.0));
    CHECK(foldedBpm(0.0) == 0.0);
    CHECK(tempoX(80.0) == doctest::Approx(0.0));
    CHECK(tempoX(113.137) == doctest::Approx(0.5).epsilon(1e-4));
    CHECK(tempoX(70.0) == doctest::Approx(tempoX(140.0)));
    CHECK(tempoX(100.0) < tempoX(120.0));
}

TEST_CASE("map: keys by the circle of fifths, relative keys on one row")
{
    const int C = 0, Am = 19, G = 14, Em = 9, F = 10, Dm = 5;  // tonic * 2 + minor
    CHECK(fifthsRow(C) == 0);
    CHECK(fifthsRow(Am) == 0);
    CHECK(fifthsRow(G) == 1);
    CHECK(fifthsRow(Em) == 1);
    CHECK(fifthsRow(F) == 11);
    CHECK(fifthsRow(Dm) == 11);
    CHECK(rowLabel(0) == "C / Am");
    CHECK(rowLabel(1) == "G / Em");
    CHECK(rowLabel(11) == "F / Dm");
    // Every key lands on one of the 12 rows, two keys per row.
    int perRow[kMapRows] = {};
    for (int key = 0; key < 24; ++key) ++perRow[fifthsRow(key)];
    for (const int n : perRow) CHECK(n == 2);
}

TEST_CASE("map: energy shade and colour")
{
    CHECK(energyShade(-20.0, -30.0, -10.0) == doctest::Approx(0.5));
    CHECK(energyShade(-40.0, -30.0, -10.0) == 0.0);
    CHECK(energyShade(0.0, -30.0, -10.0) == 1.0);
    CHECK(energyShade(-20.0, -20.0, -19.5) == 0.5);  // all about as loud
    const auto calm = energyColor(0.0), loud = energyColor(1.0);
    CHECK(calm[2] > calm[0]);  // blue
    CHECK(loud[0] > loud[2]);  // red
}
