#include "ui/scene_keys.h"

#include "ui/layout.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace sinter::ui {

namespace {

using session::SceneChain;

// One choice of a row in a drop-down list: lit when chosen. Its name is its ID.
bool choice(Hardware& hw, const Box& b, const std::string& name, bool on)
{
    const bool pressed = hw.pad(name.c_str(), b, on ? Hardware::Pad::On : Hardware::Pad::Off, false);
    hw.text({b.x, b.y, b.w, b.h - 3.0f}, name, TextKind::Plain, 18.0f, on ? hw.litText() : hw.theme().padText, Hardware::Align::Centre);
    return pressed;
}

// The Scenes key: plays the kept scenes in order, some bars each, once or round and round.
void drawChain(Hardware& hw, const Box& key, session::MixSession& mix, Notice& notice)
{
    auto& chain = mix.chain();
    if (hw.key("scenes", key, "Scenes", 20.0f, chain.on() ? Hardware::Key::Main : Hardware::Key::Plain)) hw.openList("scenes list");
    hw.downArrow(key.x + key.w - 20.0f, key.y + key.h * 0.5f, chain.on() ? hw.litText() : hw.theme().keyText);
    hw.tip(chain.on() ? "Playing the scenes in order, " + std::to_string(chain.bars()) + " bars each" : "Play the scenes in order by themselves");

    constexpr float kLine = 42.0f, kEdge = 12.0f, kWide = 344.0f;
    constexpr int kLines = 7;
    const Box list{key.x, key.y - kLines * kLine - 2.0f * kEdge - 6.0f, kWide, kLines * kLine + 2.0f * kEdge};
    if (!hw.beginList("scenes list", list)) return;
    const auto line = [&](int n) { return list.y + kEdge + static_cast<float>(n) * kLine; };
    const auto cell = [&](int at, int count, int i) {
        const float w = (kWide - 2.0f * kEdge + 8.0f) / static_cast<float>(count) - 8.0f;
        return Box{list.x + kEdge + static_cast<float>(i) * (w + 8.0f), line(at), w, kLine - 8.0f};
    };
    const Rgb ink = hw.theme().padText;

    ImGui::PushID("on");
    if (choice(hw, cell(0, 1, 0), chain.on() ? "Playing in order" : "Play in order", chain.on())) {
        if (chain.on()) mix.stopChain();
        else if (!mix.startChain()) notice.say("Save a scene first");
    }
    ImGui::PopID();
    hw.text({list.x + kEdge, line(1), kWide, kLine - 8.0f}, "Each scene plays for", TextKind::Plain, 18.0f, ink);
    for (size_t i = 0; i < SceneChain::kBarChoices.size(); ++i) {
        const int bars = SceneChain::kBarChoices[i];
        ImGui::PushID(static_cast<int>(10 + i));
        if (choice(hw, cell(2, static_cast<int>(SceneChain::kBarChoices.size()), static_cast<int>(i)), std::to_string(bars) + " bars", chain.bars() == bars))
            chain.setBars(bars);
        ImGui::PopID();
    }
    hw.text({list.x + kEdge, line(3), kWide, kLine - 8.0f}, "After the last one", TextKind::Plain, 18.0f, ink);
    ImGui::PushID("loop");
    if (choice(hw, cell(4, 2, 0), "Stop changing", !chain.loop())) chain.setLoop(false);
    if (choice(hw, cell(4, 2, 1), "Start again", chain.loop())) chain.setLoop(true);
    ImGui::PopID();
    hw.text({list.x + kEdge, line(5), kWide, kLine - 8.0f}, "Scenes come in", TextKind::Plain, 18.0f, ink);
    ImGui::PushID("entry");
    if (choice(hw, cell(6, 2, 0), "On the next bar", !mix.scenesAfterVocal())) mix.setScenesAfterVocal(false);
    if (choice(hw, cell(6, 2, 1), "After the vocal", mix.scenesAfterVocal())) mix.setScenesAfterVocal(true);
    ImGui::PopID();
    hw.endList();
}

}  // namespace

void drawSceneKeys(Hardware& hw, const Box& label, const Box& keys, session::MixSession& mix, const SceneClock& clock, int chosen,
                   Notice& notice)
{
    drawChain(hw, label, mix, notice);
    const float gap = layout::kNear, w = (keys.w + gap) / static_cast<float>(project::kScenes) - gap;
    const auto coming = clock.playing ? mix.sceneComing() : std::nullopt;
    const int now = coming && mix.sceneWaiting() ? -1 : mix.sceneNow();  // the pads show the coming one already
    const bool flash = std::fmod(std::max(0.0, clock.beat), 1.0) < 0.5;  // on each beat
    for (int n = 0; n < project::kScenes; ++n) {
        const std::string number = std::to_string(n + 1);
        const bool kept = mix.hasScene(n);
        ImGui::PushID(n);
        const Box key{keys.x + static_cast<float>(n) * (w + gap), keys.y, w, keys.h};
        const bool next = coming && coming->scene == n;
        const auto look = n == now || (next && flash) ? Hardware::Key::Main : kept ? Hardware::Key::Dark : Hardware::Key::Plain;
        const bool pressed = hw.key("scene", key, kept ? number : "+", 20.0f, look);
        const bool emptied = kept && ImGui::IsItemClicked(ImGuiMouseButton_Right);
        if (next && !std::isnan(coming->beat)) {  // bars until it is heard, in the corner
            const int bars = static_cast<int>(std::ceil((coming->beat - clock.beat) / std::max(1, clock.beatsPerBar)));
            if (bars > 0)
                hw.text({key.x, key.y + 2.0f, key.w - 8.0f, 18.0f}, std::to_string(bars), TextKind::Plain, 15.0f,
                        look == Hardware::Key::Main ? hw.litText() : look == Hardware::Key::Dark ? 0xffffff : hw.theme().keyText,
                        Hardware::Align::Right);
        }
        hw.tip(kept ? "Go to scene " + number + (mix.scenesAfterVocal() ? " after the vocal" : " on the next bar") +
                          ". Shift click: save over it. Right-click: empty it"
                    : "Save what plays now as scene " + number);
        ImGui::PopID();
        if (emptied) {
            mix.clearScene(n);
            notice.say("Scene " + number + " emptied");
        } else if (pressed && (!kept || ImGui::GetIO().KeyShift)) {
            notice.say(mix.saveScene(n) ? "Saved scene " + number : "Turn on some pads first");
        } else if (const double landing = pressed ? mix.sceneLandingBeat(chosen) : 0.0; pressed && mix.goToScene(n, landing)) {
            // The landing is worked out before goToScene: from then on the pads show the new scene.
            notice.say(!mix.sceneWaiting() ? "Scene " + number
                       : landing > 0.0     ? "Scene " + number + " after the vocal"
                                           : "Scene " + number + " on the next bar");
        }
    }
}

}  // namespace sinter::ui
