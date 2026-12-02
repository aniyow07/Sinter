#include "ui/settings_screen.h"

#include <cstdio>
#include <string>

namespace sinter::ui {

bool drawSettingsScreen(Hardware& hw, session::AppSettings& settings)
{
    const Theme& t = hw.theme();
    hw.logo(52.0f, 44.0f, 40.0f);
    hw.screen({340.0f, 28.0f, 470.0f, 84.0f}, "Settings", themeById(settings.theme).name);
    const bool back = hw.key("back", {1098.0f, 38.0f, 130.0f, 56.0f}, "Back", 20.0f, Hardware::Key::Main);

    hw.text({52.0f, 136.0f, 400.0f, 30.0f}, "Theme", TextKind::Plain, 22.0f, t.text);
    hw.well({52.0f, 172.0f, 1176.0f, 338.0f});
    int i = 0;
    for (const Theme& theme : themes()) {
        const float x = 66.0f + static_cast<float>(i % 6) * 193.0f, y = 186.0f + static_cast<float>(i / 6) * 162.0f;
        const bool chosen = theme.id == settings.theme;
        hw.row({x, y, 181.0f, 148.0f});
        hw.swatch({x + 18.0f, y + 12.0f, 145.0f, 90.0f}, theme);
        hw.text({x + 8.0f, y + 106.0f, 165.0f, 34.0f}, theme.name, TextKind::Plain, 15.0f, chosen ? t.lit.top : t.padText,
                Hardware::Align::Centre);
        ImGui::PushID(i);
        if (hw.area("theme", {x, y, 181.0f, 148.0f})) settings.theme = theme.id;
        ImGui::PopID();
        ++i;
    }

    hw.text({52.0f, 528.0f, 400.0f, 30.0f}, "Fonts", TextKind::Plain, 22.0f, t.text);
    i = 0;
    for (const FontSet& set : fontSets()) {
        ImGui::PushID(100 + i);
        if (hw.key("fonts", {52.0f + static_cast<float>(i) * 298.0f, 564.0f, 282.0f, 56.0f}, set.name, 20.0f,
                   set.id == settings.fonts ? Hardware::Key::Main : Hardware::Key::Plain))
            settings.fonts = set.id;
        ImGui::PopID();
        ++i;
    }

    char label[32];
    std::snprintf(label, sizeof(label), "Text size  %.0f%%", settings.textSize * 100.0f);
    hw.text({52.0f, 642.0f, 400.0f, 30.0f}, label, TextKind::Plain, 22.0f, t.text);
    hw.slider("size", {74.0f, 684.0f, 440.0f, 40.0f}, settings.textSize, session::kSmallestText, session::kLargestText);

    hw.text({648.0f, 642.0f, 560.0f, 30.0f}, "Guitar and piano columns", TextKind::Plain, 22.0f, t.text);
    if (hw.key("six", {648.0f, 680.0f, 282.0f, 50.0f}, settings.guitarAndPiano ? "On" : "Off", 20.0f,
               settings.guitarAndPiano ? Hardware::Key::Main : Hardware::Key::Plain))
        settings.guitarAndPiano = !settings.guitarAndPiano;
    return back || ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace sinter::ui
