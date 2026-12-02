#pragma once

// The 12 looks of the app: colours of the same hardware sampler. Pure data.

#include <cstdint>
#include <span>
#include <string_view>

namespace sinter::ui {

using Rgb = std::uint32_t;  // 0xRRGGBB

struct Bevel {  // a raised part: its top edge, face and bottom edge
    Rgb top, face, bottom;
};

struct Theme {
    enum class Label { Tape, Strip, Printed };  // how names are written

    std::string_view id;    // saved in the settings: never change one
    std::string_view name;  // for the user
    Rgb body;               // the faceplate
    bool brushed;           // brushed metal
    bool wood;              // wooden sides instead of screws
    Rgb text;               // on the faceplate
    Rgb well;               // behind the pads
    Bevel pad;              // rubber pad, dark
    Bevel lit;              // rubber pad, lit: also the main button
    Rgb waiting;            // a pad that comes in at the next bar
    Rgb none;               // where there is no pad
    Rgb padText;
    Rgb key, keyEdge, keyText;  // the plain buttons
    Rgb warn;                   // on plain buttons: record, delete
    Rgb lcd, lcdText;
    Label label;
    Rgb labelFace, labelText;
};

std::span<const Theme> themes();
const Theme& themeById(std::string_view id);  // the first one if there is none with that id

}  // namespace sinter::ui
