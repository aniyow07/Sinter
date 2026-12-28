#include "ui/pages.h"

namespace sinter::ui {

bool canOpen(Page page, bool projectOpen)
{
    return projectOpen || (page != Page::Jam && page != Page::Mix);
}

Page homePage(bool projectOpen)
{
    return projectOpen ? Page::Jam : Page::Projects;
}

std::optional<Page> pageOfNumber(int number)
{
    switch (number) {
    case 1: return Page::Projects;
    case 2: return Page::Songs;
    case 3: return Page::Jam;
    case 4: return Page::Mix;
    default: return std::nullopt;
    }
}

}  // namespace sinter::ui
