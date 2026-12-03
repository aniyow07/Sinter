#include "ui/help_screen.h"

#include "dsp/hold_effects.h"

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
    {"Shift click", "A pad plays along with its column"},
    {"Ctrl click", "Choose a lit pad, or right-click"},
    {"Double-click", "A volume goes back to normal"},
    {"Drag a name", "Move the song to another row"},
    {"Drop files", "Import songs, on any page"},
    {"Esc", "Back"},
};

}  // namespace

bool HelpScreen::draw(Hardware& hw)
{
    const Theme& t = hw.theme();
    hw.logo(52.0f, 44.0f, 40.0f);
    hw.screen({340.0f, 28.0f, 470.0f, 84.0f}, "Help", "Keys and mouse");
    const bool back = hw.key("back", {1098.0f, 38.0f, 130.0f, 56.0f}, "Back", 20.0f, Hardware::Key::Main);

    const auto line = [&](float x, float y, float keyWidth, const std::string& key, const char* does, float width) {
        hw.text({x, y, keyWidth - 12.0f, 32.0f}, key, TextKind::Plain, 21.0f, t.text);
        hw.text({x + keyWidth, y, width - keyWidth, 32.0f}, does, TextKind::Plain, 20.0f, t.text);
    };
    hw.text({52.0f, 136.0f, 500.0f, 34.0f}, "On the pads", TextKind::Plain, 24.0f, t.text);
    float y = 184.0f;
    for (const Line& l : kLines) {
        line(52.0f, y, 150.0f, l.keys, l.does, 540.0f);
        y += 43.0f;
    }
    hw.text({640.0f, 136.0f, 588.0f, 34.0f}, "Effects: hold a key, or several", TextKind::Plain, 24.0f, t.text);
    y = 184.0f;
    int key = 0;
    for (const auto& effect : dsp::HoldEffects::kEffects) {
        line(640.0f, y, 150.0f, std::to_string(++key) + " " + effect.name, effect.help, 588.0f);
        y += 43.0f;
    }
    return back || ImGui::IsKeyPressed(ImGuiKey_Escape);
}

}  // namespace sinter::ui
