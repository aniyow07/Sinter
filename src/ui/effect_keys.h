#pragma once

// The hold effects as keys on the faceplate: hold one with the mouse. Lit while held (with the
// mouse or its number key). What they do and their order: dsp::HoldEffects::kEffects.

#include "dsp/hold_effects.h"
#include "ui/hardware.h"

#include <array>

namespace sinter::ui {

// What all pages that show the keys share. The number keys 1 to 8 play the page shown.
struct EffectControls {
    static constexpr int kPerPage = 8;
    static constexpr int kPages = (dsp::HoldEffects::kCount + kPerPage - 1) / kPerPage;
    EffectControls() { amounts.fill(1.0f); }
    int page = 0;
    bool latch = false;        // a press turns an effect on until the next press
    int chosen = 0;            // in kEffects: the one the amount is about
    double rollBeats = 0.5;    // the length Stutter repeats: 1/8 (1/32 buzzes)
    std::array<float, dsp::HoldEffects::kCount> amounts;  // by kind
};

// Fills `box` with `columns` keys a row: a page of effects and the key to the other page. Returns
// the effects held with the mouse now.
dsp::HoldEffects::Held drawEffectKeys(Hardware& hw, const Box& box, int columns, float textSize, dsp::HoldEffects::Held lit,
                                      EffectControls& controls);

// Latch, the roll length and the amount of the effect pressed last, in two lines.
void drawEffectControls(Hardware& hw, const Box& box, EffectControls& controls);

}  // namespace sinter::ui
