#pragma once

// EffectTabs: which hold effects sit on which tab of the effect keys, in what order. Four
// families by default; the player can move any effect to any place. Pure data, no drawing, so it
// can be tested and saved (as effect ids in the app settings).

#include "dsp/hold_effects.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace sinter::ui {

class EffectTabs {
public:
    static constexpr int kTabs = 4;
    static constexpr int kPerTab = 6;  // the number keys 1 to 6
    static constexpr std::array<const char*, kTabs> kNames{"Repeat", "Filter", "Space", "Mod"};
    static_assert(dsp::HoldEffects::kCount <= kTabs * kPerTab, "more effects than keys: add a tab");

    EffectTabs();  // the families

    // The effect (its index in HoldEffects::kEffects) at a place; none past the end of the tab.
    std::optional<int> at(int tab, int slot) const;
    int size(int tab) const { return static_cast<int>(tabs_.at(static_cast<size_t>(tab)).size()); }
    int tabOf(int effect) const;  // -1 if unknown

    // Puts `effect` at `slot` of `tab`. In its own tab the others shift to make room. In another
    // tab it is put in if there is room (at the end, past the last one), or else it trades
    // places with the effect at `slot`. Returns whether anything moved.
    bool move(int effect, int tab, int slot);

    // Saved form: per tab, the effect ids in order.
    std::vector<std::vector<std::string>> ids() const;
    // Unknown or repeated ids are skipped, a tab past the 4th or a key past the 6th dropped, and
    // effects not named (added to the app since) go back to their family, or the first tab with
    // room. An empty list gives the families.
    static EffectTabs fromIds(const std::vector<std::vector<std::string>>& ids);

    bool operator==(const EffectTabs&) const = default;

    // Which effects toggle (a press turns them on, the next off) instead of playing while held.
    static dsp::HoldEffects::Held defaultToggles();  // none
    static std::vector<std::string> toggleIds(dsp::HoldEffects::Held toggles);
    static dsp::HoldEffects::Held togglesFromIds(const std::vector<std::string>& ids);  // unknown ids skipped

private:
    void placeMissing();  // every effect not on a tab: in its family, or else the first tab with room

    std::array<std::vector<int>, kTabs> tabs_;
};

}  // namespace sinter::ui
