#pragma once

// AppSettings: the user's choices for the whole app (not per project), one small JSON file.

#include <filesystem>
#include <string>
#include <string_view>
#include <optional>
#include <vector>

namespace sinter::session {

struct AppSettings {
    std::string theme = "silver";   // ui::Theme::id
    std::string fonts = "pixel";    // ui::FontSet id
    float textSize = 1.0f;          // 0.8 .. 1.4
    bool guitarAndPiano = false;    // show the two extra columns
    float soundDelayMs = 0.0f;      // added to what the sound device reports (Bluetooth)
    bool recordFlac = false;        // recordings and exports: FLAC, or WAV
    bool recordParts = false;       // recordings: also one file for each part
    int windowWidth = 0;            // the window as it was left, in pixels; 0: the usual size
    int windowHeight = 0;
    bool maximized = false;
    std::vector<std::vector<std::string>> effectTabs;  // per tab, effect ids in key order; empty: the families
    std::optional<std::vector<std::string>> effectToggles;  // effect ids that toggle; none: the usual ones
    bool effectsApart = false;      // the effect keys in a window of their own
    bool scenesAfterVocal = false;  // scenes come in after the vocal, not on the next bar
    double vocalBlendBeats = 1.0;   // a vocal changed for another blends over this many beats; 0: a quick cut
    int effectsX = 0, effectsY = 0;  // that window, as it was left; width 0: the usual size
    int effectsWidth = 0, effectsHeight = 0;
    bool operator==(const AppSettings&) const = default;
};

inline constexpr float kSmallestText = 0.8f;
inline constexpr float kLargestText = 1.4f;
inline constexpr int kSmallestWindow = 320;
inline constexpr float kShortestDelayMs = -100.0f;
inline constexpr float kLongestDelayMs = 300.0f;
inline constexpr double kLongestBlendBeats = 8.0;

std::string toJson(const AppSettings& settings);
AppSettings settingsFromJson(std::string_view text);  // anything missing or odd: the default

AppSettings loadSettings(const std::filesystem::path& file);  // the defaults if there is none
bool saveSettings(const std::filesystem::path& file, const AppSettings& settings);

}  // namespace sinter::session
