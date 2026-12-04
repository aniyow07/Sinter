// The effect keys' tabs: the families, moving a key, and the saved form.

#include "ui/effect_tabs.h"

#include <doctest/doctest.h>

#include <set>
#include <string>
#include <vector>

using namespace sinter::ui;
using Effects = sinter::dsp::HoldEffects;

namespace {

int effect(std::string_view id)
{
    for (int i = 0; i < Effects::kCount; ++i)
        if (Effects::kEffects[static_cast<size_t>(i)].id == id) return i;
    FAIL("unknown effect id");
    return -1;
}

std::vector<std::string> tab(const EffectTabs& tabs, int t) { return tabs.ids()[static_cast<size_t>(t)]; }

// Every effect exactly once, no tab over 6.
void checkWhole(const EffectTabs& tabs)
{
    std::set<int> seen;
    for (int t = 0; t < EffectTabs::kTabs; ++t) {
        CHECK(tabs.size(t) <= EffectTabs::kPerTab);  // no more than the number keys
        for (int slot = 0; slot < tabs.size(t); ++slot) CHECK(seen.insert(*tabs.at(t, slot)).second);
    }
    CHECK(std::ssize(seen) == Effects::kCount);
}

}  // namespace

TEST_CASE("effect tabs: the families hold every effect once")
{
    const EffectTabs tabs;
    checkWhole(tabs);
    CHECK(tab(tabs, 0).front() == "stutter");
    CHECK(tab(tabs, 1).front() == "filter");
    CHECK(tab(tabs, 2).front() == "echo");
    CHECK(tab(tabs, 3).front() == "flanger");
    CHECK_FALSE(tabs.at(0, tabs.size(0)));
    CHECK_FALSE(tabs.at(-1, 0));
    std::set<std::string> ids;
    for (const auto& e : Effects::kEffects) CHECK(ids.insert(e.id).second);  // ids are unique
}

TEST_CASE("effect tabs: a key moves within its tab, the others shift")
{
    EffectTabs tabs;
    const auto before = tab(tabs, 0);  // stutter slicer reverse backspin tape-stop gate
    CHECK(tabs.move(effect("gate"), 0, 0));
    CHECK(tab(tabs, 0) == std::vector<std::string>{"gate", "stutter", "slicer", "reverse", "backspin", "tape-stop"});
    CHECK(tabs.move(effect("gate"), 0, 9));  // past the end: last
    CHECK(tab(tabs, 0) == before);
    CHECK_FALSE(tabs.move(effect("gate"), 0, 5));  // already there
    checkWhole(tabs);
}

TEST_CASE("effect tabs: a key moves to another tab, or trades places with a full one")
{
    EffectTabs tabs;
    CHECK(tabs.move(effect("echo"), 3, 1));
    CHECK(tab(tabs, 3) == std::vector<std::string>{"flanger", "echo", "phaser", "metal"});
    CHECK(tabs.tabOf(effect("echo")) == 3);
    CHECK(tabs.move(effect("reverb"), 3, EffectTabs::kPerTab));  // dropped on the tab: at the end
    CHECK(tab(tabs, 3).back() == "reverb");
    checkWhole(tabs);

    while (tabs.size(0) < EffectTabs::kPerTab) CHECK(tabs.move(*tabs.at(1, 0), 0, EffectTabs::kPerTab));
    const int full = *tabs.at(0, 2), moving = *tabs.at(2, 0);
    CHECK(tabs.move(moving, 0, 2));  // tab 1 is full: the two trade places
    CHECK(*tabs.at(0, 2) == moving);
    CHECK(*tabs.at(2, 0) == full);
    CHECK(tabs.size(0) == EffectTabs::kPerTab);
    checkWhole(tabs);

    CHECK_FALSE(tabs.move(moving, 4, 0));
    CHECK_FALSE(tabs.move(-1, 0, 0));
}

TEST_CASE("effect tabs: saved and read back; odd or old lists still give every effect")
{
    EffectTabs tabs;
    tabs.move(effect("phone"), 0, 0);
    tabs.move(effect("freeze"), 3, 0);
    CHECK(EffectTabs::fromIds(tabs.ids()) == tabs);
    CHECK(EffectTabs::fromIds({}) == EffectTabs{});

    // Unknown and repeated ids skipped, a fifth tab dropped, missing effects back in their family.
    const EffectTabs odd = EffectTabs::fromIds({{"echo", "nope", "echo"}, {}, {}, {}, {"stutter"}});
    checkWhole(odd);
    CHECK(tab(odd, 0) == std::vector<std::string>{"echo", "stutter", "slicer", "reverse", "backspin", "tape-stop"});
    CHECK(odd.tabOf(effect("gate")) == 2);  // its family is full: after the others, the first tab with room
    CHECK(tab(odd, 2).front() == "throw");

    // More than 6 on a tab: the rest go back to their family.
    const EffectTabs crowded = EffectTabs::fromIds({{"echo", "throw", "ping-pong", "reverb", "freeze", "flanger", "phaser", "metal", "stutter"}});
    checkWhole(crowded);
    CHECK(crowded.size(0) == EffectTabs::kPerTab);
    CHECK(crowded.tabOf(effect("stutter")) == 2);  // its family is full: the first tab with room left
}

TEST_CASE("effect toggles: the usual ones, saved as ids and read back")
{
    CHECK(EffectTabs::defaultToggles() == 0);  // all play only while held
    const Effects::Held some = Effects::bit(Effects::Kind::AutoWah) | Effects::bit(Effects::Kind::Metal);
    CHECK(EffectTabs::togglesFromIds(EffectTabs::toggleIds(some)) == some);
    CHECK(EffectTabs::togglesFromIds({"freeze", "nope"}) == Effects::bit(Effects::Kind::Freeze));
    CHECK(EffectTabs::togglesFromIds({}) == 0);
}
