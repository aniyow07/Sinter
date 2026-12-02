#pragma once

// AppSettings: the user's choices for the whole app (not per project), one small JSON file.

#include <filesystem>
#include <string>
#include <string_view>

namespace sinter::session {

struct AppSettings {
    std::string theme = "silver";   // ui::Theme::id
    std::string fonts = "pixel";    // ui::FontSet id
    float textSize = 1.0f;          // 0.8 .. 1.4
    bool guitarAndPiano = false;    // show the two extra columns
    bool operator==(const AppSettings&) const = default;
};

inline constexpr float kSmallestText = 0.8f;
inline constexpr float kLargestText = 1.4f;

std::string toJson(const AppSettings& settings);
AppSettings settingsFromJson(std::string_view text);  // anything missing or odd: the default

AppSettings loadSettings(const std::filesystem::path& file);  // the defaults if there is none
bool saveSettings(const std::filesystem::path& file, const AppSettings& settings);

}  // namespace sinter::session
