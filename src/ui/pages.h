#pragma once

// The pages of the app, and the ways between them that do not depend on what is drawn.

#include <optional>

namespace sinter::ui {

enum class Page { Projects, Songs, Jam, Mix, Visuals, Settings, Help };

// The pads and the mix are a project's: without one they stay shut.
bool canOpen(Page page, bool projectOpen);
// Where Esc leads: the pads, or the projects while none is open.
Page homePage(bool projectOpen);
// Ctrl and a number: 1 to 4 are the named keys of the bottom row, in their order.
std::optional<Page> pageOfNumber(int number);

}  // namespace sinter::ui
