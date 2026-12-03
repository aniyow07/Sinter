#include "ui/notice.h"

#include "ui/hardware.h"

#include <utility>

namespace sinter::ui {

void Notice::say(std::string text)
{
    text_ = std::move(text);
    until_ = ImGui::GetTime() + kSeconds;
}

void Notice::draw(Hardware& hw)
{
    if (ImGui::GetTime() >= until_) return;
    const Box b = Hardware::kHeaderScreen;  // covers no key
    hw.panel(b);
    hw.text({b.x + 20.0f, b.y, b.w - 40.0f, b.h}, text_, TextKind::Lcd, 20.0f, hw.theme().lcdText, Hardware::Align::Centre);
}

}  // namespace sinter::ui
