#include "ui/effect_tabs.h"

#include <algorithm>
#include <span>
#include <string_view>

namespace sinter::ui {

namespace {

using Kind = dsp::HoldEffects::Kind;
using Effects = dsp::HoldEffects;

// The families, in key order.
constexpr Kind kRepeat[]{Kind::Stutter, Kind::Slicer, Kind::Reverse, Kind::Backspin, Kind::TapeStop, Kind::Gate};
constexpr Kind kFilter[]{Kind::Filter, Kind::BassCut, Kind::AutoWah, Kind::Telephone, Kind::Crush, Kind::LoFi};
constexpr Kind kSpace[]{Kind::Echo, Kind::EchoThrow, Kind::PingPong, Kind::Reverb, Kind::Freeze, Kind::Fade};
constexpr Kind kMod[]{Kind::Flanger, Kind::Phaser, Kind::Metal};
constexpr std::array<std::span<const Kind>, EffectTabs::kTabs> kFamilies{kRepeat, kFilter, kSpace, kMod};

int indexOf(Kind kind)
{
    for (int i = 0; i < Effects::kCount; ++i)
        if (Effects::kEffects[static_cast<size_t>(i)].kind == kind) return i;
    return -1;
}

int indexOf(std::string_view id)
{
    for (int i = 0; i < Effects::kCount; ++i)
        if (Effects::kEffects[static_cast<size_t>(i)].id == id) return i;
    return -1;
}

int familyOf(int effect)
{
    const Kind kind = Effects::kEffects[static_cast<size_t>(effect)].kind;
    for (size_t t = 0; t < kFamilies.size(); ++t)
        if (std::ranges::find(kFamilies[t], kind) != kFamilies[t].end()) return static_cast<int>(t);
    return -1;
}

bool valid(int effect) { return effect >= 0 && effect < Effects::kCount; }

// Every effect once: the families in order, then any without one.
std::vector<int> familyOrder()
{
    std::vector<int> order;
    for (const auto family : kFamilies)
        for (const Kind kind : family) order.push_back(indexOf(kind));
    for (int effect = 0; effect < Effects::kCount; ++effect)
        if (std::ranges::find(order, effect) == order.end()) order.push_back(effect);
    return order;
}

}  // namespace

EffectTabs::EffectTabs()
{
    placeMissing();
}

std::optional<int> EffectTabs::at(int tab, int slot) const
{
    if (tab < 0 || tab >= kTabs || slot < 0 || slot >= size(tab)) return std::nullopt;
    return tabs_[static_cast<size_t>(tab)][static_cast<size_t>(slot)];
}

int EffectTabs::tabOf(int effect) const
{
    for (size_t t = 0; t < tabs_.size(); ++t)
        if (std::ranges::find(tabs_[t], effect) != tabs_[t].end()) return static_cast<int>(t);
    return -1;
}

bool EffectTabs::move(int effect, int tab, int slot)
{
    const int from = tabOf(effect);
    if (from < 0 || tab < 0 || tab >= kTabs || slot < 0) return false;
    auto& source = tabs_[static_cast<size_t>(from)];
    auto& target = tabs_[static_cast<size_t>(tab)];
    const auto was = std::ranges::find(source, effect) - source.begin();
    if (from == tab) {
        const auto to = std::min<std::ptrdiff_t>(slot, std::ssize(target) - 1);
        if (to == was) return false;
        target.erase(target.begin() + was);
        target.insert(target.begin() + to, effect);
        return true;
    }
    if (std::ssize(target) < kPerTab) {
        source.erase(source.begin() + was);
        target.insert(target.begin() + std::min<std::ptrdiff_t>(slot, std::ssize(target)), effect);
        return true;
    }
    const auto to = std::min<std::ptrdiff_t>(slot, kPerTab - 1);
    std::swap(source[static_cast<size_t>(was)], target[static_cast<size_t>(to)]);
    return true;
}

std::vector<std::vector<std::string>> EffectTabs::ids() const
{
    std::vector<std::vector<std::string>> out;
    for (const auto& tab : tabs_) {
        auto& names = out.emplace_back();
        for (const int effect : tab) names.emplace_back(Effects::kEffects[static_cast<size_t>(effect)].id);
    }
    return out;
}

EffectTabs EffectTabs::fromIds(const std::vector<std::vector<std::string>>& ids)
{
    EffectTabs tabs;
    if (ids.empty()) return tabs;
    for (auto& tab : tabs.tabs_) tab.clear();
    for (size_t t = 0; t < ids.size() && t < tabs.tabs_.size(); ++t)
        for (const std::string& id : ids[t])
            if (const int effect = indexOf(id); valid(effect) && tabs.tabOf(effect) < 0 && std::ssize(tabs.tabs_[t]) < kPerTab)
                tabs.tabs_[t].push_back(effect);
    tabs.placeMissing();
    return tabs;
}

void EffectTabs::placeMissing()
{
    // In their families first, so one effect that does not fit does not push out the next family.
    std::vector<int> left;
    for (const int effect : familyOrder()) {
        if (tabOf(effect) >= 0) continue;
        const int family = familyOf(effect);
        if (family >= 0 && std::ssize(tabs_[static_cast<size_t>(family)]) < kPerTab) tabs_[static_cast<size_t>(family)].push_back(effect);
        else left.push_back(effect);
    }
    for (const int effect : left)
        for (auto& tab : tabs_)
            if (std::ssize(tab) < kPerTab) {
                tab.push_back(effect);
                break;
            }
}

Effects::Held EffectTabs::defaultToggles()
{
    return 0;  // every effect plays only while held, until the player makes one a toggle
}

std::vector<std::string> EffectTabs::toggleIds(Effects::Held toggles)
{
    std::vector<std::string> ids;
    for (const auto& effect : Effects::kEffects)
        if ((toggles & Effects::bit(effect.kind)) != 0) ids.emplace_back(effect.id);
    return ids;
}

Effects::Held EffectTabs::togglesFromIds(const std::vector<std::string>& ids)
{
    Effects::Held toggles = 0;
    for (const std::string& id : ids)
        if (const int effect = indexOf(id); valid(effect)) toggles |= Effects::bit(Effects::kEffects[static_cast<size_t>(effect)].kind);
    return toggles;
}

}  // namespace sinter::ui
