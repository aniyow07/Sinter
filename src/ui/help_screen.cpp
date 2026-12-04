#include "ui/help_screen.h"

#include "dsp/hold_effects.h"
#include "ui/effect_tabs.h"

#include <string>

namespace sinter::ui {

namespace {

struct Line {
    const char* keys;
    const char* does;
};

constexpr Line kLines[] = {
    {"Space", "Play or stop"},
    {"M", "Mute the part you pressed last"},
    {"S", "Solo: hear only that part"},
    {"R", "Record"},
    {"Ctrl Z", "Undo"},
    {"Ctrl Y", "Redo (or Ctrl Shift Z)"},
    {"F1", "This page"},
    {"F11", "Full screen"},
    {"Shift click", "A pad plays along with its column"},
    {"Ctrl click", "Choose a lit pad, or right-click"},
    {"Double-click", "A volume goes back to normal"},
    {"Shift scene", "Save the pads as that scene"},
    {"Drag a name", "Move the song to another row"},
    {"Drop files", "Import songs, on any page"},
    {"Esc", "Back"},
};

}  // namespace

bool HelpScreen::draw(Hardware& hw, const EffectTabs& tabs)
{
    const Theme& t = hw.theme();
    hw.header("Help", "Keys and mouse");
    const bool back = hw.backKey();

    const auto line = [&](float x, float y, float keyWidth, const std::string& key, const char* does, float width) {
        hw.text({x, y, keyWidth - 12.0f, 32.0f}, key, TextKind::Plain, 21.0f, t.text);
        hw.text({x + keyWidth, y, width - keyWidth, 32.0f}, does, TextKind::Plain, 20.0f, t.text);
    };
    hw.text({52.0f, 136.0f, 500.0f, 34.0f}, "On the pads", TextKind::Plain, 24.0f, t.text);
    float y = 184.0f;
    for (const Line& l : kLines) {
        line(52.0f, y, 150.0f, l.keys, l.does, 540.0f);
        y += 38.0f;
    }
    hw.text({640.0f, 136.0f, 588.0f, 34.0f}, "Effects: Tab for the next family", TextKind::Plain, 24.0f, t.text);
    y = 178.0f;
    for (int tab = 0; tab < EffectTabs::kTabs; ++tab) {
        hw.text({640.0f, y, 588.0f, 26.0f}, EffectTabs::kNames[static_cast<size_t>(tab)], TextKind::Name, 19.0f, t.text);
        y += 25.0f;
        for (int slot = 0; slot < tabs.size(tab); ++slot) {
            const auto& effect = dsp::HoldEffects::kEffects[static_cast<size_t>(*tabs.at(tab, slot))];
            line(640.0f, y, 150.0f, std::to_string(slot + 1) + " " + effect.name, effect.help, 588.0f);
            y += 25.0f;
        }
    }
    return back || ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace sinter::ui
