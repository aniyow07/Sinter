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
    s.effectTabs = {{"echo", "stutter"}, {}, {"lo-fi"}};
    s.effectToggles = std::vector<std::string>{"wah", "freeze"};
    s.effectsApart = true;
    s.scenesAfterVocal = true;
    s.vocalBlendBeats = 2.0;
    s.effectsX = -1500;  // on a screen left of the main one
    s.effectsY = 40;
    s.effectsWidth = 520;
    s.effectsHeight = 400;
    REQUIRE(saveSettings(file, s));  // over the old one
    CHECK(loadSettings(file) == s);
}

TEST_CASE("settings: odd effect tabs keep only the names")
{
    const AppSettings s = settingsFromJson(R"({"effectTabs":[["echo",3,null],"gate",[]]})");
    CHECK(s.effectTabs == std::vector<std::vector<std::string>>{{"echo"}, {}, {}});
    CHECK(settingsFromJson(R"({"effectTabs":"echo"})").effectTabs.empty());
}

TEST_CASE("settings: a damaged file gives the defaults, odd values are put right")
{
    for (const char* text : {"", "{", "[]", "7", "\xFF", "{\"theme\":3,\"textSize\":\"big\",\"guitarAndPiano\":1}"})
        CHECK(settingsFromJson(text) == AppSettings{});
    CHECK(settingsFromJson("{\"textSize\":50}").textSize == kLargestText);
    CHECK(settingsFromJson("{\"textSize\":-1}").textSize == kSmallestText);
    CHECK(settingsFromJson("{\"windowWidth\":5,\"windowHeight\":900}").windowWidth == 0);
    CHECK(settingsFromJson("{\"soundDelayMs\":9000}").soundDelayMs == kLongestDelayMs);
    CHECK(settingsFromJson("{\"vocalBlendBeats\":99}").vocalBlendBeats == kLongestBlendBeats);
    CHECK(settingsFromJson("{\"vocalBlendBeats\":-1}").vocalBlendBeats == 0.0);
}
