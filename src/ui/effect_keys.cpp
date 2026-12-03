#include "ui/effect_keys.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace sinter::ui {

using Effects = dsp::HoldEffects;

Effects::Held drawEffectKeys(Hardware& hw, const Box& box, int columns, float textSize, Effects::Held lit, EffectControls& controls)
{
    constexpr float kGap = 10.0f;
    constexpr int kKeys = EffectControls::kPerPage + 1;
    const int rows = (kKeys + columns - 1) / columns;
    const float w = (box.w + kGap) / static_cast<float>(columns) - kGap;
    const float h = (box.h + kGap) / static_cast<float>(rows) - kGap;
    const auto place = [&](int i) {
        return Box{box.x + static_cast<float>(i % columns) * (w + kGap), box.y + static_cast<float>(i / columns) * (h + kGap), w, h};
    };
    const bool narrow = w < 100.0f;  // the number above the name
    std::array<std::string, Effects::kEffects.size()> labels;
    std::array<std::string_view, Effects::kEffects.size()> views;
    for (size_t i = 0; i < labels.size(); ++i) {
        labels[i] = (narrow ? "" : std::to_string(i % EffectControls::kPerPage + 1) + " ") + Effects::kEffects[i].name;
        views[i] = labels[i];
    }
    textSize = hw.fit(views, TextKind::Plain, textSize, w - (narrow ? 6.0f : 16.0f));

    Effects::Held held = 0, shown = 0;
    const int first = controls.page * EffectControls::kPerPage;
    for (int i = 0; i < EffectControls::kPerPage && first + i < Effects::kCount; ++i) {
        const auto n = static_cast<size_t>(first + i);
        const auto& effect = Effects::kEffects[n];
        const Effects::Held bit = Effects::bit(effect.kind);
        shown |= bit;
        const Box b = place(i);
        ImGui::PushID(first + i);
        const bool on = (lit & bit) != 0;
        hw.key("effect", b, narrow ? std::string() : labels[n], textSize, on ? Hardware::Key::Main : Hardware::Key::Plain);
        if (narrow) {
            const Rgb ink = on ? hw.litText() : hw.theme().keyText;
            hw.text({b.x, b.y + 5.0f, b.w, b.h * 0.4f}, std::to_string(i + 1), TextKind::Plain, textSize, ink, Hardware::Align::Centre);
            hw.text({b.x + 2.0f, b.y + b.h * 0.48f, b.w - 4.0f, b.h * 0.42f}, effect.name, TextKind::Plain, textSize, ink, Hardware::Align::Centre);
        }
        if (ImGui::IsItemActive()) {
            held |= bit;
            controls.chosen = first + i;
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) controls.chosen = first + i;
        hw.tip(std::string(controls.latch ? "Press: " : "Hold: ") + effect.help);
        ImGui::PopID();
    }
    // Effects of another page may be on (latched): the key lights up.
    const std::string page = "Page " + std::to_string(controls.page + 1) + "/" + std::to_string(EffectControls::kPages);
    if (hw.key("page", place(EffectControls::kPerPage), page, narrow ? 16.0f : textSize,
               (lit & ~shown) != 0 ? Hardware::Key::Main : Hardware::Key::Dark))
        controls.page = (controls.page + 1) % EffectControls::kPages;
    hw.tip("More effects (Tab)");
    return held;
}

void drawEffectControls(Hardware& hw, const Box& box, EffectControls& controls)
{
    const float gap = 8.0f, h = (box.h - gap) * 0.5f, half = (box.w - gap) * 0.5f;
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

}  // namespace sinter::ui
