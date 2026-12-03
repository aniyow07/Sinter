#include "ui/effect_keys.h"

#include <array>
#include <string>

namespace sinter::ui {

dsp::HoldEffects::Held drawEffectKeys(Hardware& hw, const Box& box, int columns, float textSize, dsp::HoldEffects::Held lit)
{
    using Effects = dsp::HoldEffects;
    constexpr float kGap = 10.0f;
    const int rows = (Effects::kCount + columns - 1) / columns;
    const float w = (box.w + kGap) / static_cast<float>(columns) - kGap;
    const float h = (box.h + kGap) / static_cast<float>(rows) - kGap;
    Effects::Held held = 0;
    const bool narrow = w < 100.0f;  // the number above the name
    std::array<std::string, Effects::kEffects.size()> labels;
    std::array<std::string_view, Effects::kEffects.size()> views;
    for (size_t i = 0; i < labels.size(); ++i) {
        labels[i] = (narrow ? "" : std::to_string(i + 1) + " ") + Effects::kEffects[i].name;
        views[i] = labels[i];
    }
    textSize = hw.fit(views, TextKind::Plain, textSize, w - (narrow ? 6.0f : 16.0f));
    for (int i = 0; i < Effects::kCount; ++i) {
        const auto& effect = Effects::kEffects[static_cast<size_t>(i)];
        const Effects::Held bit = Effects::bit(effect.kind);
        const Box b{box.x + static_cast<float>(i % columns) * (w + kGap), box.y + static_cast<float>(i / columns) * (h + kGap), w, h};
        ImGui::PushID(i);
        const bool on = (lit & bit) != 0;
        const std::string number = std::to_string(i + 1);
        hw.key("effect", b, narrow ? std::string() : labels[static_cast<size_t>(i)], textSize, on ? Hardware::Key::Main : Hardware::Key::Plain);
        if (narrow) {
            const Rgb ink = on ? hw.litText() : hw.theme().keyText;
            hw.text({b.x, b.y + 5.0f, b.w, b.h * 0.4f}, number, TextKind::Plain, textSize, ink, Hardware::Align::Centre);
            hw.text({b.x + 2.0f, b.y + b.h * 0.48f, b.w - 4.0f, b.h * 0.42f}, effect.name, TextKind::Plain, textSize, ink, Hardware::Align::Centre);
        }
        if (ImGui::IsItemActive()) held |= bit;
        hw.tip(std::string("Hold: ") + effect.help);
        ImGui::PopID();
    }
    return held;
}

}  // namespace sinter::ui
