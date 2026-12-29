#include "ui/settings_screen.h"

#include "audio/recorder.h"
#include "ui/layout.h"

#include <SDL3/SDL_misc.h>

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace sinter::ui {

namespace {

using namespace layout;

// Four columns, and groups of a title with its keys under it.
constexpr float kLeft = Hardware::kLeft, kWide = Hardware::kRight - kLeft;
constexpr float kColumn = (kWide - 3.0f * kNear) / 4.0f, kKeyHeight = 44.0f, kUnderTitle = 28.0f;
constexpr float kRecordings = kContentEnd - kKeyEdge - kKeyHeight;
constexpr float kSliders = kRecordings - kUnderTitle - kApartRow - kKeyHeight;
constexpr float kFonts = kSliders - kUnderTitle - kApartRow - kKeyHeight;
constexpr float kThemes = kTitle + kUnderTitle;
constexpr Box kThemeWell{kLeft, kThemes, kWide, kFonts - kUnderTitle - kApart - kThemes};

constexpr float column(int n) { return kLeft + static_cast<float>(n) * (kColumn + kNear); }
constexpr Box inColumn(int n, float y) { return {column(n), y, kColumn, kKeyHeight}; }
constexpr Box titleOver(int n, float y) { return {column(n), y - kUnderTitle, kColumn, 24.0f}; }

// What Sinter is made with, and the terms (docs/DESIGN.md, Model licences).
bool drawCredits(Hardware& hw)
{
    hw.header("Credits", "Sinter " SINTER_VERSION);
    static constexpr const char* kLines[] = {
        "Song sections: SongFormer (CC BY 4.0), with its encoders MuQ (weights CC BY-NC 4.0,",
        "non-commercial use only) and MusicFM (MIT).",
        "Vocals: Mel-Band RoFormer by Kimberley Jensen (MIT).",
        "Other stems: Demucs by Meta (code MIT; the licence of its weights is not clear).",
        "Beats and Beat 1: Beat This! (MIT). Key: drone v2 (MIT).",
        "Time-stretch and pitch: Signalsmith Stretch (MIT).",
        "Fonts (SIL Open Font License): VT323, Silkscreen, Saira, Michroma, Caveat Brush,",
        "Barlow, Share Tech Mono, Atkinson Hyperlegible. Permanent Marker (Apache License 2.0).",
        "The font licences are in the fonts folder.",
    };
    float y = 160.0f;
    for (const char* line : kLines) {
        hw.text({Hardware::kLeft, y, Hardware::kRight - Hardware::kLeft, 36.0f}, line, TextKind::Plain, 21.0f, hw.theme().text);
        y += 46.0f;
    }
    constexpr float kWidth = 130.0f;
    return hw.key("back", {Hardware::kHeaderKeysEnd - kWidth, Hardware::kHeaderKey, kWidth, Hardware::kHeaderKeyHeight}, "Back", 20.0f, Hardware::Key::Main) ||
           ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace

void SettingsScreen::draw(Hardware& hw, session::AppSettings& settings)
{
    if (credits_) {
        if (drawCredits(hw)) credits_ = false;
        return;
    }
    const Theme& t = hw.theme();
    const auto title = [&](int n, float y, std::string_view text) { hw.text(titleOver(n, y), text, TextKind::Plain, 22.0f, t.text); };
    const auto lit = [](bool on) { return on ? Hardware::Key::Main : Hardware::Key::Plain; };
    hw.header("Settings", themeById(settings.theme).name);

    title(0, kThemes, "Theme");
    hw.well(kThemeWell);
    constexpr float kInset = 12.0f;
    constexpr float kCellWidth = (kThemeWell.w - 2.0f * kInset + kNear) / 6.0f - kNear, kCellHeight = (kThemeWell.h - 2.0f * kInset + kNear) / 2.0f - kNear;
    int i = 0;
    for (const Theme& theme : themes()) {
        const float x = kThemeWell.x + kInset + static_cast<float>(i % 6) * (kCellWidth + kNear);
        const float y = kThemeWell.y + kInset + static_cast<float>(i / 6) * (kCellHeight + kNear);
        const bool chosen = theme.id == settings.theme;
        constexpr float kSwatch = 104.0f, kName = 32.0f;
        hw.row({x, y, kCellWidth, kCellHeight});
        hw.swatch({x + (kCellWidth - kSwatch) * 0.5f, y + 8.0f, kSwatch, kCellHeight - 8.0f - kName}, theme);
        hw.text({x + 8.0f, y + kCellHeight - kName, kCellWidth - 16.0f, kName - 4.0f}, theme.name, TextKind::Plain, 15.0f, chosen ? t.lit.top : t.padText,
                Hardware::Align::Centre);
        ImGui::PushID(i);
        if (hw.area("theme", {x, y, kCellWidth, kCellHeight})) settings.theme = theme.id;
        ImGui::PopID();
        ++i;
    }

    title(0, kFonts, "Fonts");
    i = 0;
    for (const FontSet& set : fontSets()) {
        ImGui::PushID(100 + i);
        if (hw.key("fonts", inColumn(i, kFonts), set.name, 20.0f, lit(set.id == settings.fonts))) settings.fonts = set.id;
        ImGui::PopID();
        ++i;
    }

    const auto sliderIn = [](int n) { return Box{column(n) + 22.0f, kSliders, kColumn - 60.0f, kKeyHeight}; };  // room for half its handle
    char label[32];
    std::snprintf(label, sizeof(label), "Text size  %.0f%%", settings.textSize * 100.0f);
    title(0, kSliders, label);
    hw.slider("size", sliderIn(0), settings.textSize, session::kSmallestText, session::kLargestText);

    // Bluetooth headphones are late: this keeps the lights on the beat.
    std::snprintf(label, sizeof(label), "Sound delay  %.0f ms", settings.soundDelayMs);
    title(1, kSliders, label);
    float steps = settings.soundDelayMs / 100.0f;  // the slider moves in steps of 0.05
    if (hw.slider("delay", sliderIn(1), steps, session::kShortestDelayMs / 100.0f, session::kLongestDelayMs / 100.0f))
        settings.soundDelayMs = steps * 100.0f;

    title(2, kSliders, "Guitar and piano columns");
    if (hw.key("six", inColumn(2, kSliders), settings.guitarAndPiano ? "On" : "Off", 20.0f, lit(settings.guitarAndPiano)))
        settings.guitarAndPiano = !settings.guitarAndPiano;
    title(3, kSliders, "Made with");
    if (hw.key("credits", inColumn(3, kSliders), "Credits", 20.0f)) credits_ = true;

    title(0, kRecordings, "Recordings and exports");
    constexpr float kHalf = (kColumn - kNear) * 0.5f;
    if (hw.key("wav", {kLeft, kRecordings, kHalf, kKeyHeight}, "WAV", 20.0f, lit(!settings.recordFlac))) settings.recordFlac = false;
    if (hw.key("flac", {kLeft + kHalf + kNear, kRecordings, kHalf, kKeyHeight}, "FLAC", 20.0f, lit(settings.recordFlac))) settings.recordFlac = true;
    if (hw.key("parts", inColumn(1, kRecordings), "Also record each part alone", 18.0f, lit(settings.recordParts)))
        settings.recordParts = !settings.recordParts;
    if (hw.key("folder", inColumn(2, kRecordings), "Open the folder", 18.0f)) {
        std::error_code ignored;
        std::filesystem::create_directories(Recorder::defaultFolder(), ignored);
        const auto folder = Recorder::defaultFolder().u8string();
        SDL_OpenURL(std::string(folder.begin(), folder.end()).c_str());
    }
    if (hw.key("effects", inColumn(3, kRecordings), "Effect keys as new", 18.0f)) {
        settings.effectTabs.clear();
        settings.effectToggles.reset();
    }
    hw.tip(settings.effectTabs.empty() ? "The effect keys are in their families" : "Puts every effect key back in its family, and back to Hold or Toggle as new");
}

}  // namespace sinter::ui
