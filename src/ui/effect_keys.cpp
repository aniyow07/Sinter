#include "ui/effect_keys.h"

#include "ui/layout.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <string>

namespace sinter::ui {

using Effects = dsp::HoldEffects;

namespace {

// Where a dragged key would land: a place on a tab (past the last key: at the end).
struct Target {
    int tab = -1;
    int slot = 0;
};

bool hovered() { return ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem); }

// The family tabs. While a key is dragged, resting on a tab opens it.
void drawTabs(Hardware& hw, const Box& box, Effects::Held lit, EffectControls& controls, Target& target)
{
    constexpr float kGap = layout::kJoined;
    constexpr int kTabs = EffectTabs::kTabs;
    const float w = (box.w + kGap) / static_cast<float>(kTabs) - kGap;
    std::array<std::string_view, kTabs> names;
    for (int t = 0; t < kTabs; ++t) names[static_cast<size_t>(t)] = EffectTabs::kNames[static_cast<size_t>(t)];
    const float size = hw.fit(names, TextKind::Plain, 16.0f, w - Hardware::keyMargin(w));
    for (int t = 0; t < kTabs; ++t) {
        const Box b{box.x + static_cast<float>(t) * (w + kGap), box.y, w, box.h};
        ImGui::PushID(t);
        if (hw.key("tab", b, names[static_cast<size_t>(t)], size, t == controls.tab ? Hardware::Key::Main : Hardware::Key::Dark)) controls.tab = t;
        if (controls.moving >= 0 && hovered()) {
            controls.tab = t;
            target = {t, EffectTabs::kPerTab};
        }
        hw.tip(controls.moving >= 0 ? "Drop here: to the end of this tab" : "Effects of this family (Tab: the next one)");
        Effects::Held on = 0;  // a lamp on the tab while one of its effects plays (latched)
        for (int slot = 0; slot < controls.tabs.size(t); ++slot)
            on |= Effects::bit(Effects::kEffects[static_cast<size_t>(*controls.tabs.at(t, slot))].kind);
        if (t != controls.tab && (lit & on) != 0) hw.led({b.x + b.w - 11.0f, b.y + 4.0f, 7.0f, 7.0f}, true);
        ImGui::PopID();
    }
}

// The keys of one tab in `box`, `columns` a row. A Ctrl-press starts moving one; while one moves,
// `target` is set to the place under the mouse.
Effects::Held drawTabKeys(Hardware& hw, const Box& box, int columns, float textSize, int tab, Effects::Held lit, EffectControls& controls,
                          Target& target)
{
    constexpr float kGap = layout::kNear, kRowGap = layout::kNearRow;
    constexpr int kKeys = EffectTabs::kPerTab;
    const int rows = (kKeys + columns - 1) / columns;
    const float w = (box.w + kGap) / static_cast<float>(columns) - kGap;
    const float h = (box.h + kRowGap) / static_cast<float>(rows) - kRowGap;
    const auto place = [&](int i) {
        return Box{box.x + static_cast<float>(i % columns) * (w + kGap), box.y + static_cast<float>(i / columns) * (h + kRowGap), w, h};
    };
    const bool narrow = w < 100.0f;  // the number above the name
    const int count = controls.tabs.size(tab);
    std::array<std::string, kKeys> labels;
    std::array<std::string_view, kKeys> views;
    for (int i = 0; i < count; ++i) {
        const auto& effect = Effects::kEffects[static_cast<size_t>(*controls.tabs.at(tab, i))];
        labels[static_cast<size_t>(i)] = (narrow ? "" : std::to_string(i + 1) + " ") + effect.name;
        views[static_cast<size_t>(i)] = labels[static_cast<size_t>(i)];
    }
    textSize = hw.fit(std::span(views).first(static_cast<size_t>(count)), TextKind::Plain, textSize, w - (narrow ? 6.0f : 16.0f));

    Effects::Held held = 0;
    ImGui::PushID(tab);
    for (int i = 0; i < kKeys; ++i) {
        const Box b = place(i);
        ImGui::PushID(i);
        if (i >= count) {  // an empty place: shown only while a key is dragged, to drop it there
            if (controls.moving >= 0) {
                hw.well(b);
                hw.area("empty", b);
                if (hovered()) target = {tab, i};
            }
            ImGui::PopID();
            continue;
        }
        const int n = *controls.tabs.at(tab, i);
        const auto& effect = Effects::kEffects[static_cast<size_t>(n)];
        const Effects::Held bit = Effects::bit(effect.kind);
        const bool on = (lit & bit) != 0;
        hw.key("effect", b, narrow ? std::string() : labels[static_cast<size_t>(i)], textSize, on ? Hardware::Key::Main : Hardware::Key::Plain);
        if (narrow) {
            const Rgb ink = on ? hw.litText() : hw.theme().keyText;
            hw.text({b.x, b.y + 5.0f, b.w, b.h * 0.4f}, std::to_string(i + 1), TextKind::Plain, textSize, ink, Hardware::Align::Centre);
            hw.text({b.x + 2.0f, b.y + b.h * 0.48f, b.w - 4.0f, b.h * 0.42f}, effect.name, TextKind::Plain, textSize, ink, Hardware::Align::Centre);
        }
        const bool toggles = (controls.toggles & bit) != 0;
        if (toggles) hw.led({b.x + b.w - 12.0f, b.y + 6.0f, 6.0f, 6.0f}, on);  // a toggle key: lit while on
        if (ImGui::IsItemActivated() && ImGui::GetIO().KeyCtrl) controls.moving = n;
        if (ImGui::IsItemActivated() && ImGui::GetIO().KeyShift && controls.moving < 0) {
            controls.toggles ^= bit;
            controls.togglesChanged = true;
            controls.switching = n;
        }
        if (controls.switching == n && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) controls.switching = -1;
        if (ImGui::IsItemActive() && controls.moving < 0 && controls.switching != n) {
            held |= bit;
            controls.chosen = n;
            controls.tab = tab;  // the number keys play this family now
        }
        if (controls.moving >= 0 && hovered()) target = {tab, i};
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) controls.chosen = n;
        hw.tip(controls.moving >= 0 ? std::string("Drop here")
                                    : std::string(controls.latch || toggles ? "Press: " : "Hold: ") + effect.help +
                                          ". Shift-click: " + (toggles ? "play while held" : "press on, press off") + ". Ctrl-drag: move it");
        ImGui::PopID();
    }
    ImGui::PopID();
    return held;
}

// While a key moves it follows the mouse; it lands on `target` when let go.
void finishMove(Hardware& hw, EffectControls& controls, const Target& target)
{
    if (controls.moving < 0) return;
    const ImVec2 mouse = ImGui::GetIO().MousePos, origin = hw.at(0.0f, 0.0f);
    const Box ghost{(mouse.x - origin.x) / hw.scale() + 12.0f, (mouse.y - origin.y) / hw.scale() + 8.0f, 96.0f, 30.0f};
    hw.row(ghost);
    hw.text(ghost, Effects::kEffects[static_cast<size_t>(controls.moving)].name, TextKind::Plain, 16.0f, hw.theme().text, Hardware::Align::Centre);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (target.tab >= 0 && controls.tabs.move(controls.moving, target.tab, target.slot)) controls.arranged = true;
        controls.moving = -1;
    }
}

}  // namespace

Effects::Held drawEffectKeys(Hardware& hw, const Box& tabsBox, const Box& box, int columns, float textSize, Effects::Held lit,
                             EffectControls& controls)
{
    controls.tab = std::clamp(controls.tab, 0, EffectTabs::kTabs - 1);
    Target target;
    drawTabs(hw, tabsBox, lit, controls, target);
    const Effects::Held held = drawTabKeys(hw, box, columns, textSize, controls.tab, lit, controls, target);
    finishMove(hw, controls, target);
    return held;
}

void drawEffectControls(Hardware& hw, const Box& box, EffectControls& controls)
{
    const float gap = layout::kNear, h = (box.h - gap) * 0.5f, half = (box.w - gap) * 0.5f;
    if (hw.key("latch", {box.x, box.y, half, h}, "Latch", 16.0f, controls.latch ? Hardware::Key::Main : Hardware::Key::Plain))
        controls.latch = !controls.latch;
    hw.tip(controls.latch ? "On: press an effect to turn it on, press again to turn it off" : "Off: an effect plays while you hold its key");
    const int note = static_cast<int>(std::lround(4.0 / controls.rollBeats));
    if (hw.key("roll", {box.x + half + gap, box.y, half, h}, "Roll 1/" + std::to_string(note), 16.0f))
        controls.rollBeats = controls.rollBeats <= 0.125 ? 1.0 : controls.rollBeats * 0.5;
    hw.tip("How long Stutter repeats: a 1/4, 1/8, 1/16 or 1/32 note. Works while it plays");

    const auto& effect = Effects::kEffects[static_cast<size_t>(std::clamp(controls.chosen, 0, Effects::kCount - 1))];
    float& amount = controls.amounts[static_cast<size_t>(effect.kind)];
    const Box line{box.x, box.y + h + gap, box.w, h};
    hw.text({line.x, line.y, 76.0f, line.h}, effect.name, TextKind::Plain, 15.0f, hw.theme().text);
    const Box bar{line.x + 80.0f, line.y, line.w - 128.0f, line.h};
    hw.area("amount", bar);
    if (ImGui::IsItemActive()) amount = std::clamp((ImGui::GetIO().MousePos.x - hw.at(bar.x, 0.0f).x) / (bar.w * hw.scale()), 0.0f, 1.0f);
    hw.progress({bar.x, bar.y + bar.h * 0.5f - 6.0f, bar.w, 12.0f}, amount);
    hw.tip(std::string("How much ") + effect.name + ". Press or right-click another effect to choose it");
    hw.text({line.x + line.w - 44.0f, line.y, 44.0f, line.h}, std::to_string(static_cast<int>(std::lround(amount * 100.0f))) + "%", TextKind::Plain, 15.0f,
            hw.theme().text, Hardware::Align::Right);
}

void drawDetachKey(Hardware& hw, const Box& box, EffectControls& controls)
{
    if (hw.iconKey("detach", box, Hardware::Icon::Detach, Hardware::Key::Dark)) controls.apart = true;
    hw.tip("Put the effects in a window of their own: on another screen, or beside this one");
}

void drawEffectsAway(Hardware& hw, const Box& box, EffectControls& controls)
{
    hw.well(box);
    hw.text({box.x + 12.0f, box.y + 16.0f, box.w - 24.0f, 30.0f}, "Effects are in", TextKind::Plain, 18.0f, hw.theme().text, Hardware::Align::Centre);
    hw.text({box.x + 12.0f, box.y + 44.0f, box.w - 24.0f, 30.0f}, "their own window", TextKind::Plain, 18.0f, hw.theme().text, Hardware::Align::Centre);
    if (hw.key("bring back", {box.x + 16.0f, box.y + 90.0f, box.w - 32.0f, 48.0f}, "Bring back", 18.0f)) controls.apart = false;
    hw.tip("Puts the effect keys back here, and closes their window");
}

Effects::Held drawEffectsWindow(Hardware& hw, Effects::Held lit, EffectControls& controls)
{
    // Every family at once, a row each; the number keys play the family pressed last (lit name).
    constexpr float kTop = 36.0f, kRow = 64.0f, kRowGap = 12.0f, kName = 100.0f;
    Target target;
    Effects::Held held = 0;
    for (int t = 0; t < EffectTabs::kTabs; ++t) {
        const float y = kTop + static_cast<float>(t) * (kRow + kRowGap);
        ImGui::PushID(t);
        const bool shown = t == controls.tab;
        if (hw.key("family", {40.0f, y, kName - 10.0f, kRow}, EffectTabs::kNames[static_cast<size_t>(t)], 16.0f,
                   shown ? Hardware::Key::Main : Hardware::Key::Dark))
            controls.tab = t;
        if (controls.moving >= 0 && hovered()) target = {t, EffectTabs::kPerTab};
        hw.tip(controls.moving >= 0 ? "Drop here: to the end of this row" : "Keys 1 to 6 play this row");
        ImGui::PopID();
        held |= drawTabKeys(hw, {40.0f + kName, y, kEffectsFace.width - 80.0f - kName - 44.0f, kRow}, 6, 17.0f, t, lit, controls, target);
    }
    finishMove(hw, controls, target);
    if (hw.iconKey("attach", {kEffectsFace.width - 72.0f, kTop, 32.0f, kRow}, Hardware::Icon::Attach, Hardware::Key::Dark)) controls.apart = false;
    hw.tip("Back into the main window");
    drawEffectControls(hw, {40.0f, kTop + 4.0f * (kRow + kRowGap) + 4.0f, kEffectsFace.width - 80.0f, 62.0f}, controls);
    return held;
}

}  // namespace sinter::ui
