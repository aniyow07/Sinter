#pragma once

// The hold effects as keys on the faceplate: hold one with the mouse. Lit while held (with the
// mouse or its number key). What they do: dsp::HoldEffects::kEffects; where they sit: EffectTabs.

#include "dsp/hold_effects.h"
#include "ui/effect_tabs.h"
#include "ui/hardware.h"

#include <array>

namespace sinter::ui {

// What all pages that show the keys share. The number keys 1 to 6 play the tab shown.
struct EffectControls {
    EffectControls() { amounts.fill(1.0f); }
    EffectTabs tabs;
    bool arranged = false;     // `tabs` changed: save them
    int tab = 0;               // shown
    int moving = -1;           // in kEffects: the effect being dragged to another place (Ctrl-drag)
    bool apart = false;        // in a window of their own (EffectsWindow)
    dsp::HoldEffects::Held toggles = EffectTabs::defaultToggles();  // these toggle; the rest play while held
    bool togglesChanged = false;  // save them
    int switching = -1;        // in kEffects: Shift-clicked to switch Hold / Toggle; not played until let go
    bool latch = false;        // a press turns an effect on until the next press
    int chosen = 0;            // in kEffects: the one the amount is about
    double rollBeats = 0.5;    // the length Stutter repeats: 1/8 (1/32 buzzes)
    std::array<float, dsp::HoldEffects::kCount> amounts;  // by kind
};

// The family tabs in `tabs`, and the keys of the tab shown in `keys`, `columns` a row. Ctrl-drag
// a key to move it: onto another key, an empty place or a tab. Returns the effects held with the
// mouse now.
dsp::HoldEffects::Held drawEffectKeys(Hardware& hw, const Box& tabs, const Box& keys, int columns, float textSize,
                                      dsp::HoldEffects::Held lit, EffectControls& controls);

// Latch, the roll length and the amount of the effect pressed last, in two lines.
void drawEffectControls(Hardware& hw, const Box& box, EffectControls& controls);

// The small key beside the tabs that puts the effects in a window of their own.
void drawDetachKey(Hardware& hw, const Box& box, EffectControls& controls);
// Where the effects were, while they are in their own window: a note and a key to bring them back.
void drawEffectsAway(Hardware& hw, const Box& box, EffectControls& controls);

// The effects' own window: its faceplate, and everything on it (every family at once). Returns the effects held with the
// mouse there.
inline constexpr Hardware::Faceplate kEffectsFace{860.0f, 450.0f, {40.0f, 408.0f, 780.0f, 24.0f}};
dsp::HoldEffects::Held drawEffectsWindow(Hardware& hw, dsp::HoldEffects::Held lit, EffectControls& controls);

}  // namespace sinter::ui
