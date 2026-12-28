#pragma once

// The spacing every page keeps to, in faceplate units: parts that work together sit closer than
// groups do, so the groups can be told apart at a glance.

namespace sinter::ui::layout {

inline constexpr float kJoined = 4.0f;  // between the parts of one control (a row of tabs)
inline constexpr float kNear = 8.0f;    // between the keys of a group
inline constexpr float kApart = 16.0f;  // between groups
inline constexpr float kKeyEdge = 4.0f;    // a key's lower edge hangs this far below its box
// The same downwards, from the box of a key to the next box.
inline constexpr float kNearRow = kNear + kKeyEdge, kApartRow = kApart + kKeyEdge;

// Every page: titles, what they are about, the bottom row (NavBar).
inline constexpr float kTitle = 128.0f, kTitleHeight = 28.0f;
inline constexpr float kContent = 160.0f, kContentEnd = 680.0f;  // with the edge of the last keys
inline constexpr float kNav = kContentEnd + kApartRow, kNavHeight = 54.0f;
// The lines the header, the pads, the panel beside them and the bottom row share.
inline constexpr float kPads = 216.0f, kPadsEnd = 980.0f, kSide = kPadsEnd + kApart;

}  // namespace sinter::ui::layout
