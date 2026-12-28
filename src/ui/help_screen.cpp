#include "ui/help_screen.h"

#include "dsp/hold_effects.h"
#include "ui/effect_tabs.h"
#include "ui/layout.h"

#include <iterator>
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
    {"N", "Shuffle: other parts that fit"},
    {"R", "Record"},
    {"Ctrl Z", "Undo"},
    {"Ctrl Y", "Redo (or Ctrl Shift Z)"},
    {"Ctrl 1 to 4", "Projects, Songs, Jam, Mix"},
    {"Esc", "Back to the pads"},
    {"F1", "This page"},
    {"F11", "Full screen"},
    {"Shift click", "A pad plays along with its column"},
    {"Ctrl click", "Choose a lit pad, or right-click"},
    {"Double-click", "A volume goes back to normal"},
    {"Shift scene", "Save the pads as that scene"},
    {"Drag a name", "Move the song to another row"},
    {"Drop files", "Import songs, on any page"},
};

}  // namespace

void HelpScreen::draw(Hardware& hw, const EffectTabs& tabs)
{
    using namespace layout;
    const Theme& t = hw.theme();
    hw.header("Help", "Keys and mouse");

    constexpr float kLeft = Hardware::kLeft, kKeys = 132.0f;
    hw.text({kLeft, kTitle, 440.0f, kTitleHeight}, "Keys and mouse", TextKind::Plain, 24.0f, t.text);
    float y = kContent;
    constexpr float kStep = (kContentEnd - kContent) / static_cast<float>(std::size(kLines));
    for (const Line& l : kLines) {
        hw.text({kLeft, y, kKeys - kNear, kStep}, l.keys, TextKind::Plain, 19.0f, t.text);
        hw.text({kLeft + kKeys, y, 316.0f, kStep}, l.does, TextKind::Plain, 18.0f, t.text);
        y += kStep;
    }

    // The effects by family, its name beside the first.
    constexpr float kFamilies = 532.0f, kNames = kFamilies + 84.0f, kDoes = kNames + 116.0f, kBetween = 12.0f;
    hw.text({kFamilies, kTitle, Hardware::kRight - kFamilies, kTitleHeight}, "Effects: keys 1 to 6, Tab for the next family", TextKind::Plain, 24.0f, t.text);
    constexpr float kEffectStep = (kContentEnd - kContent - (EffectTabs::kTabs - 1) * kBetween) / static_cast<float>(dsp::HoldEffects::kCount);
    y = kContent;
    for (int tab = 0; tab < EffectTabs::kTabs; ++tab) {
        hw.text({kFamilies, y, kNames - kFamilies - kNear, kEffectStep}, EffectTabs::kNames[static_cast<size_t>(tab)], TextKind::Plain, 19.0f, t.text);
        for (int slot = 0; slot < tabs.size(tab); ++slot) {
            const auto& effect = dsp::HoldEffects::kEffects[static_cast<size_t>(*tabs.at(tab, slot))];
            hw.text({kNames, y, kDoes - kNames - kNear, kEffectStep}, std::to_string(slot + 1) + " " + effect.name, TextKind::Plain, 18.0f, t.text);
            hw.text({kDoes, y, Hardware::kRight - kDoes, kEffectStep}, effect.help, TextKind::Plain, 17.0f, t.text);
            y += kEffectStep;
        }
        y += kBetween;
    }
}

}  // namespace sinter::ui
