// The app-wide settings file.

#include "session/app_settings.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <fstream>

using namespace sinter::session;

TEST_CASE("settings: saved and loaded again")
{
    sinter::test::TempDir dir("settings");
    const auto file = dir.path() / "new folder" / "settings.json";
    CHECK(loadSettings(file) == AppSettings{});  // no file yet
    AppSettings s{"navy", "marker", 1.15f, true, 120.0f, true, true};
    REQUIRE(saveSettings(file, s));
    CHECK(loadSettings(file) == s);
    s.windowWidth = 1600;
    s.windowHeight = 1000;
    s.maximized = true;
    s.theme = "wood-amber";
    REQUIRE(saveSettings(file, s));  // over the old one
    CHECK(loadSettings(file) == s);
}

TEST_CASE("settings: a damaged file gives the defaults, odd values are put right")
{
    for (const char* text : {"", "{", "[]", "7", "\xFF", "{\"theme\":3,\"textSize\":\"big\",\"guitarAndPiano\":1}"})
        CHECK(settingsFromJson(text) == AppSettings{});
    CHECK(settingsFromJson("{\"textSize\":50}").textSize == kLargestText);
    CHECK(settingsFromJson("{\"textSize\":-1}").textSize == kSmallestText);
    CHECK(settingsFromJson("{\"windowWidth\":5,\"windowHeight\":900}").windowWidth == 0);
    CHECK(settingsFromJson("{\"soundDelayMs\":9000}").soundDelayMs == kLongestDelayMs);
}
