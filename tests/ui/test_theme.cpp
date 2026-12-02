// Themes and font sets: the choices offered in the settings.

#include "ui/fonts.h"
#include "ui/theme.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>

using namespace sinter::ui;

namespace {

double luminance(Rgb c)
{
    const auto channel = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * channel(((c >> 16) & 255) / 255.0) + 0.7152 * channel(((c >> 8) & 255) / 255.0) + 0.0722 * channel((c & 255) / 255.0);
}

double contrast(Rgb a, Rgb b)
{
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

}  // namespace

TEST_CASE("themes: 12 with their own ids, and an unknown id gives the first")
{
    std::set<std::string_view> ids;
    for (const auto& t : themes()) ids.insert(t.id);
    CHECK(ids.size() == 12);
    CHECK(themeById("silver").id == "silver");
    CHECK(themeById("no such theme").id == themes().front().id);
    CHECK(fontSetById("no such set").id == "pixel");
    CHECK(fontSets().size() == 4);
}

TEST_CASE("themes: the text can be read on what it stands on")
{
    for (const auto& t : themes()) {
        INFO(std::string(t.id));
        CHECK(contrast(t.text, t.body) >= 4.5);
        CHECK(contrast(t.keyText, t.key) >= 4.5);
        CHECK(contrast(t.warn, t.key) >= 3.0);
        CHECK(contrast(t.lcdText, t.lcd) >= 4.5);
        CHECK(contrast(t.padText, t.pad.face) >= 3.0);
        CHECK(contrast(t.label == Theme::Label::Printed ? t.body : t.labelFace, t.labelText) >= 4.5);
    }
}
