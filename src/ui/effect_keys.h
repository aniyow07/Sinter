#pragma once

// The hold effects as keys on the faceplate: hold one with the mouse. Lit while held (with the
// mouse or its number key). What they do and their order: dsp::HoldEffects::kEffects.

#include "dsp/hold_effects.h"
#include "ui/hardware.h"

namespace sinter::ui {

// Fills `box` with `columns` keys a row. Returns the effects held with the mouse now.
dsp::HoldEffects::Held drawEffectKeys(Hardware& hw, const Box& box, int columns, float textSize, dsp::HoldEffects::Held lit);

}  // namespace sinter::ui
