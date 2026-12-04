#include "ui/settings_screen.h"

#include "audio/recorder.h"

#include <SDL3/SDL_misc.h>

#include <cstdio>
#include <filesystem>
#include <string>

namespace sinter::ui {

namespace {

// What Sinter is made with, and the terms (docs/DESIGN.md, model weight licences).
bool drawCredits(Hardware& hw)
{
    hw.header("Credits", "Made with");
    static constexpr const char* kLines[] = {
        "Song sections: SongFormer (CC BY 4.0), with its encoders MuQ (weights CC BY-NC 4.0)",
        "and MusicFM (weights for non-commercial use). Sinter is free and non-commercial.",
        "Stems: Mel-Band RoFormer (Kimberley Jensen), HT Demucs fine-tuned and 6-stem (MIT).",
        "Beats and Beat 1: Beat This! (MIT). Key: drone v2 (MIT).",
        "Time-stretch and pitch: Signalsmith Stretch (MIT).",
        "Fonts (SIL Open Font License): VT323, Silkscreen, Saira, Michroma, Caveat Brush,",
        "Barlow, Share Tech Mono, Atkinson Hyperlegible. Permanent Marker (Apache License 2.0).",
        "The font licences are in assets/fonts.",
    };
    float y = 160.0f;
    for (const char* line : kLines) {
        hw.text({Hardware::kLeft, y, Hardware::kRight - Hardware::kLeft, 36.0f}, line, TextKind::Plain, 21.0f, hw.theme().text);
        y += 46.0f;
    }
    return hw.backKey() || ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace

bool SettingsScreen::draw(Hardware& hw, session::AppSettings& settings)
{
    if (credits_) {
        if (drawCredits(hw)) credits_ = false;
        return false;
    }
    const Theme& t = hw.theme();
    hw.header("Settings", themeById(settings.theme).name);
    const bool back = hw.backKey();

    hw.text({52.0f, 136.0f, 400.0f, 30.0f}, "Theme", TextKind::Plain, 22.0f, t.text);
    hw.well({52.0f, 172.0f, 1176.0f, 286.0f});
    int i = 0;
    for (const Theme& theme : themes()) {
        const float x = 66.0f + static_cast<float>(i % 6) * 193.0f, y = 186.0f + static_cast<float>(i / 6) * 135.0f;
        const bool chosen = theme.id == settings.theme;
        hw.row({x, y, 181.0f, 124.0f});
        hw.swatch({x + 34.0f, y + 10.0f, 113.0f, 72.0f}, theme);
        hw.text({x + 8.0f, y + 85.0f, 165.0f, 32.0f}, theme.name, TextKind::Plain, 15.0f, chosen ? t.lit.top : t.padText,
                Hardware::Align::Centre);
        ImGui::PushID(i);
        if (hw.area("theme", {x, y, 181.0f, 124.0f})) settings.theme = theme.id;
        ImGui::PopID();
        ++i;
    }

    hw.text({52.0f, 470.0f, 400.0f, 30.0f}, "Fonts", TextKind::Plain, 22.0f, t.text);
    i = 0;
    for (const FontSet& set : fontSets()) {
        ImGui::PushID(100 + i);
        if (hw.key("fonts", {52.0f + static_cast<float>(i) * 298.0f, 504.0f, 282.0f, 50.0f}, set.name, 20.0f,
                   set.id == settings.fonts ? Hardware::Key::Main : Hardware::Key::Plain))
            settings.fonts = set.id;
        ImGui::PopID();
        ++i;
    }

    char label[32];
    std::snprintf(label, sizeof(label), "Text size  %.0f%%", settings.textSize * 100.0f);
    hw.text({52.0f, 572.0f, 400.0f, 30.0f}, label, TextKind::Plain, 22.0f, t.text);
    hw.slider("size", {74.0f, 610.0f, 250.0f, 40.0f}, settings.textSize, session::kSmallestText, session::kLargestText);

    hw.text({700.0f, 572.0f, 320.0f, 30.0f}, "Guitar and piano columns", TextKind::Plain, 22.0f, t.text);
    if (hw.key("six", {700.0f, 606.0f, 282.0f, 50.0f}, settings.guitarAndPiano ? "On" : "Off", 20.0f,
               settings.guitarAndPiano ? Hardware::Key::Main : Hardware::Key::Plain))
        settings.guitarAndPiano = !settings.guitarAndPiano;

    // Bluetooth headphones are late: this keeps the lights and the visuals on the beat.
    std::snprintf(label, sizeof(label), "Sound delay  %.0f ms", settings.soundDelayMs);
    hw.text({374.0f, 572.0f, 300.0f, 30.0f}, label, TextKind::Plain, 22.0f, t.text);
    float steps = settings.soundDelayMs / 100.0f;  // the slider moves in steps of 0.05
    if (hw.slider("delay", {396.0f, 610.0f, 250.0f, 40.0f}, steps, session::kShortestDelayMs / 100.0f, session::kLongestDelayMs / 100.0f))
        settings.soundDelayMs = steps * 100.0f;
    if (hw.key("credits", {1046.0f, 606.0f, 182.0f, 50.0f}, "Credits", 20.0f)) credits_ = true;

    hw.text({52.0f, 672.0f, 600.0f, 30.0f}, "Recordings and exports", TextKind::Plain, 22.0f, t.text);
    const auto lit = [](bool on) { return on ? Hardware::Key::Main : Hardware::Key::Plain; };
    if (hw.key("wav", {52.0f, 706.0f, 134.0f, 48.0f}, "WAV", 20.0f, lit(!settings.recordFlac))) settings.recordFlac = false;
    if (hw.key("flac", {198.0f, 706.0f, 134.0f, 48.0f}, "FLAC", 20.0f, lit(settings.recordFlac))) settings.recordFlac = true;
    if (hw.key("parts", {350.0f, 706.0f, 330.0f, 48.0f}, "Also record each part alone", 18.0f, lit(settings.recordParts)))
        settings.recordParts = !settings.recordParts;
    if (hw.key("folder", {698.0f, 706.0f, 284.0f, 48.0f}, "Open the folder", 18.0f)) {
        std::error_code ignored;
        std::filesystem::create_directories(Recorder::defaultFolder(), ignored);
        const auto folder = Recorder::defaultFolder().u8string();
        SDL_OpenURL(std::string(folder.begin(), folder.end()).c_str());
    }
    if (hw.key("effects", {1000.0f, 706.0f, 228.0f, 48.0f}, "Effect keys as new", 18.0f)) {
        settings.effectTabs.clear();
        settings.effectToggles.reset();
    }
    hw.tip(settings.effectTabs.empty() ? "The effect keys are in their families" : "Puts every effect key back in its family, and back to Hold or Toggle as new");
    return back || ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace sinter::ui
