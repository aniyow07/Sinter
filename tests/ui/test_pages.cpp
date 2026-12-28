// The ways between the pages, the spacing they share and the beat lights at their top.

#include "ui/hardware.h"
#include "ui/layout.h"
#include "ui/now_playing.h"
#include "ui/pages.h"

#include <doctest/doctest.h>

using namespace sinter::ui;

TEST_CASE("pages: without a project only the pads and the mix stay shut")
{
    for (const Page page : {Page::Projects, Page::Songs, Page::Visuals, Page::Settings, Page::Help}) {
        CHECK(canOpen(page, false));
        CHECK(canOpen(page, true));
    }
    for (const Page page : {Page::Jam, Page::Mix}) {
        CHECK_FALSE(canOpen(page, false));
        CHECK(canOpen(page, true));
    }
}

TEST_CASE("pages: Esc leads to the pads, or to the projects while none is open")
{
    CHECK(homePage(true) == Page::Jam);
    CHECK(homePage(false) == Page::Projects);
    for (const bool open : {false, true}) CHECK(canOpen(homePage(open), open));
}

TEST_CASE("pages: Ctrl 1 to 4 are the named keys in their order")
{
    CHECK(pageOfNumber(1) == Page::Projects);
    CHECK(pageOfNumber(2) == Page::Songs);
    CHECK(pageOfNumber(3) == Page::Jam);
    CHECK(pageOfNumber(4) == Page::Mix);
    CHECK_FALSE(pageOfNumber(0));
    CHECK_FALSE(pageOfNumber(5));
}

TEST_CASE("layout: groups stand further apart than the parts in them, and the bottom row fits")
{
    using namespace layout;
    CHECK(kJoined < kNear);
    CHECK(kNear < kApart);
    CHECK(kNearRow < kApartRow);
    CHECK(kContent >= kTitle + kTitleHeight);
    CHECK(kNav >= kContentEnd + kApart);
    CHECK(kNav + kNavHeight + kKeyEdge <= Hardware::kMessageLine.y);
}

TEST_CASE("pages: the light of the beat heard, also before the first beat")
{
    CHECK(beatLight(0.0, 4) == 0);
    CHECK(beatLight(3.99, 4) == 3);
    CHECK(beatLight(4.0, 4) == 0);
    CHECK(beatLight(-0.5, 4) == 3);
    CHECK(beatLight(-4.0, 4) == 0);
    CHECK(beatLight(5.2, 3) == 2);
}
