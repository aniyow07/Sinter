#include "ui/hardware.h"

#include <algorithm>
#include <cmath>

namespace sinter::ui {

namespace {

Rgb mix(Rgb a, Rgb b, float t)
{
    Rgb out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const float x = static_cast<float>((a >> shift) & 255u), y = static_cast<float>((b >> shift) & 255u);
        out |= static_cast<Rgb>(std::lround(x + (y - x) * t)) << shift;
    }
    return out;
}

constexpr Rgb kShell = 0x17191a;  // screen frame and the dark key

}  // namespace

ImU32 Hardware::colour(Rgb c, float alpha) const
{
    return IM_COL32((c >> 16) & 255u, (c >> 8) & 255u, c & 255u, static_cast<int>(alpha * 255.0f));
}

Rgb Hardware::litText() const
{
    const Rgb face = theme_.lit.face;
    return ((face >> 16) & 255u) * 3 + ((face >> 8) & 255u) * 6 + (face & 255u) < 1000 ? 0xffffff : kShell;
}

void Hardware::rect(const Box& b, Rgb c, float round)
{
    draw_->AddRectFilled(at(b.x, b.y), at(b.x + b.w, b.y + b.h), colour(c), round * scale_);
}

void Hardware::bevel(const Box& b, const Bevel& v, float round)
{
    rect(b, v.bottom, round);
    rect({b.x, b.y, b.w, b.h - 4.0f}, v.top, round);
    rect({b.x, b.y + 2.0f, b.w, b.h - 6.0f}, v.face, round);
}

void Hardware::begin(const char* id)
{
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->Pos);
    ImGui::SetNextWindowSize(view->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(3);
    draw_ = ImGui::GetWindowDrawList();
    scale_ = std::min(view->Size.x / kWidth, view->Size.y / kHeight);
    origin_ = {std::floor(view->Pos.x + (view->Size.x - kWidth * scale_) * 0.5f),
               std::floor(view->Pos.y + (view->Size.y - kHeight * scale_) * 0.5f)};

    // The faceplate fills the whole window, whatever its shape.
    const ImVec2 far(view->Pos.x + view->Size.x, view->Pos.y + view->Size.y);
    draw_->AddRectFilled(view->Pos, far, colour(theme_.body));
    if (theme_.brushed) {  // fine vertical lines, a little lighter and darker
        int n = 0;
        const float step = std::max(2.0f, 2.0f * scale_);
        for (float x = view->Pos.x; x < far.x; x += step, ++n) {
            const int shade = (n * 7 + n / 3 * 5) % 9;  // irregular, but always the same
            if (shade < 5) draw_->AddRectFilled({x, view->Pos.y}, {x + step, far.y}, colour(shade < 3 ? 0xffffff : 0x000000, shade < 3 ? 0.035f : 0.025f));
        }
    }
    if (theme_.wood) {
        const float w = 24.0f * scale_;
        for (const float left : {view->Pos.x, far.x - w}) {
            draw_->AddRectFilled({left, view->Pos.y}, {left + w, far.y}, colour(0x6b3f20));
            for (int i = 0; i < 6; ++i) {
                const float x = left + (2.0f + static_cast<float>(i) * 4.0f) * scale_;
                draw_->AddRectFilled({x, view->Pos.y}, {x + (i % 2 == 0 ? 2.0f : 1.0f) * scale_, far.y}, colour(i % 2 == 0 ? 0x7a4a27 : 0x5a3318));
            }
        }
    } else {
        const float inset = 23.0f * scale_, r = 9.0f * scale_;
        const float angles[] = {-0.2f, 0.7f, -1.2f, 1.2f};
        int i = 0;
        for (const ImVec2 c : {ImVec2(view->Pos.x + inset, view->Pos.y + inset), ImVec2(far.x - inset, view->Pos.y + inset),
                               ImVec2(view->Pos.x + inset, far.y - inset), ImVec2(far.x - inset, far.y - inset)}) {
            draw_->AddCircleFilled(c, r + scale_, colour(0x5c6162));
            draw_->AddCircleFilled(c, r, colour(0x84898a));
            const float dx = std::cos(angles[i]) * r * 0.9f, dy = std::sin(angles[i]) * r * 0.9f;
            draw_->AddLine({c.x - dx, c.y - dy}, {c.x + dx, c.y + dy}, colour(0x4a4e4f), 2.5f * scale_);
            ++i;
        }
    }
}

void Hardware::end()
{
    ImGui::End();
    draw_ = nullptr;
}

void Hardware::text(const Box& box, std::string_view text, TextKind kind, float size, Rgb c, Align align)
{
    ImFont* font = fonts_.font(set_, kind);
    const float bigger = kind == TextKind::Logo ? 1.0f : textSize_;
    float px = size * set_.faces[static_cast<size_t>(kind)].scale * bigger * scale_;
    const float room = box.w * scale_;
    const char* first = text.data();
    const auto measure = [&](std::string_view s) { return font->CalcTextSizeA(px, FLT_MAX, 0.0f, s.data(), s.data() + s.size()); };
    std::string cut;
    ImVec2 took = measure({first, text.size()});
    if (took.x > room) {
        px *= std::max(0.7f, room / took.x);
        took = measure(text);
        cut = text;
        while (took.x > room + 1.0f && !cut.empty()) {  // still too long: cut whole characters
            do cut.pop_back();
            while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0u) == 0x80u);
            if (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0u) == 0xC0u) cut.pop_back();
            took = measure(cut + "...");
        }
        if (cut.size() < text.size()) text = cut += "...";
    }
    float x = box.x * scale_ + origin_.x;
    if (align == Align::Centre) x += (room - took.x) * 0.5f;
    else if (align == Align::Right) x += room - took.x;
    const float y = box.y * scale_ + origin_.y + (box.h * scale_ - took.y) * 0.5f;
    draw_->AddText(font, px, {std::floor(x), std::floor(y)}, colour(c), text.data(), text.data() + text.size());
}

void Hardware::screen(const Box& b, std::string_view first, std::string_view second)
{
    rect(b, kShell, 4.0f);
    rect({b.x + 8.0f, b.y + 8.0f, b.w - 16.0f, b.h - 16.0f}, theme_.lcd, 1.0f);
    const float line = (b.h - 24.0f) * 0.5f;
    text({b.x + 22.0f, b.y + 12.0f, b.w - 44.0f, line}, first, TextKind::Lcd, 24.0f, theme_.lcdText);
    text({b.x + 22.0f, b.y + 12.0f + line, b.w - 44.0f, line}, second, TextKind::Lcd, 24.0f, theme_.lcdText);
}

void Hardware::well(const Box& b)
{
    rect(b, theme_.well, 5.0f);
}

void Hardware::row(const Box& b)
{
    bevel(b, theme_.pad, 4.0f);
}

void Hardware::nameLabel(const Box& b, std::string_view name, float size, float tilt, bool onRow)
{
    const float pad = 12.0f;
    if (theme_.label == Theme::Label::Printed) {
        text({b.x + pad, b.y, b.w - 2.0f * pad, b.h}, name, TextKind::Name, size, onRow ? theme_.padText : theme_.labelText);
        return;
    }
    const float t = theme_.label == Theme::Label::Tape ? tilt : 0.0f;
    draw_->AddQuadFilled(at(b.x, b.y + t), at(b.x + b.w, b.y - t), at(b.x + b.w, b.y + b.h - t), at(b.x, b.y + b.h + t),
                         colour(theme_.labelFace));
    text({b.x + pad, b.y, b.w - 2.0f * pad, b.h}, name, TextKind::Name, size, theme_.labelText);
}

bool Hardware::area(const char* id, const Box& b)
{
    ImGui::SetCursorScreenPos(at(b.x, b.y));
    return ImGui::InvisibleButton(id, {b.w * scale_, b.h * scale_});
}

bool Hardware::key(const char* id, const Box& b, std::string_view label, float size, Key kind)
{
    const bool clicked = area(id, b);
    const bool held = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    Rgb face = theme_.key, edge = theme_.keyEdge, ink = theme_.keyText;
    if (kind == Key::Main) {
        face = theme_.lit.face;
        edge = theme_.lit.bottom;
        ink = litText();
    } else if (kind == Key::Dark) {
        face = kShell;
        edge = 0x000000;
        ink = 0xffffff;
    } else if (kind == Key::Warn) {
        ink = theme_.warn;
    }
    if (hovered) face = mix(face, 0xffffff, 0.12f);
    const float down = held ? 3.0f : 0.0f;  // pressed: sinks into the faceplate
    rect({b.x, b.y + 4.0f, b.w, b.h}, edge, 4.0f);
    rect({b.x, b.y + down, b.w, b.h}, mix(face, 0xffffff, 0.35f), 4.0f);
    rect({b.x, b.y + down + 1.0f, b.w, b.h - 1.0f}, face, 4.0f);
    text({b.x + 8.0f, b.y + down, b.w - 16.0f, b.h}, label, TextKind::Plain, size, ink, Align::Centre);
    return clicked;
}

bool Hardware::slider(const char* id, const Box& b, float& value, float low, float high)
{
    area(id, b);
    bool changed = false;
    if (ImGui::IsItemActive()) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - at(b.x, b.y).x) / (b.w * scale_), 0.0f, 1.0f);
        const float now = std::round((low + t * (high - low)) * 20.0f) / 20.0f;
        changed = now != value;
        value = now;
    }
    const float y = b.y + b.h * 0.5f, x = b.x + b.w * (value - low) / (high - low);
    rect({b.x, y - 4.0f, b.w, 8.0f}, mix(theme_.text, theme_.body, 0.5f), 3.0f);
    rect({b.x + 1.0f, y - 3.0f, b.w - 2.0f, 6.0f}, kShell, 3.0f);
    rect({x - 22.0f, y - 14.0f, 44.0f, 31.0f}, 0x0c0d0d, 3.0f);
    rect({x - 22.0f, y - 14.0f, 44.0f, 28.0f}, 0x2b2e2f, 3.0f);
    rect({x - 2.0f, y - 14.0f, 4.0f, 28.0f}, 0xffffff, 0.0f);
    return changed;
}

bool Hardware::fader(const char* id, const Box& b, float& value, float low, float high, bool live)
{
    area(id, b);
    bool changed = false;
    const float travel = b.h - 44.0f;
    if (live && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        changed = value != 1.0f;
        value = 1.0f;
    } else if (live && ImGui::IsItemActive() && ImGui::GetIO().MouseClickedLastCount[ImGuiMouseButton_Left] < 2) {
        const float t = std::clamp((ImGui::GetIO().MousePos.y - at(0.0f, b.y + 22.0f).y) / (travel * scale_), 0.0f, 1.0f);
        const float now = std::round((high - t * (high - low)) * 100.0f) / 100.0f;
        changed = now != value;
        value = now;
    }
    const float x = b.x + b.w * 0.5f, y = b.y + travel * (high - value) / (high - low);
    rect({x - 4.0f, b.y, 8.0f, b.h}, mix(theme_.text, theme_.body, 0.5f), 3.0f);
    rect({x - 3.0f, b.y + 1.0f, 6.0f, b.h - 2.0f}, kShell, 3.0f);
    rect({x - 14.0f, y + 3.0f, 28.0f, 44.0f}, 0x0c0d0d, 3.0f);
    rect({x - 14.0f, y, 28.0f, 44.0f}, 0x2b2e2f, 3.0f);
    rect({x - 14.0f, y + 20.0f, 28.0f, 4.0f}, live ? 0xffffff : 0x6a6e70, 0.0f);
    return changed;
}

bool Hardware::pad(const char* id, const Box& b, Pad state, bool chosen)
{
    if (state == Pad::None) {
        rect(b, theme_.none, 4.0f);
        return false;
    }
    const bool clicked = area(id, b);
    Bevel v = state == Pad::On ? theme_.lit : theme_.pad;
    if (state == Pad::Waiting) v = {mix(theme_.waiting, 0xffffff, 0.2f), theme_.waiting, mix(theme_.waiting, 0x000000, 0.35f)};
    if (ImGui::IsItemHovered() || ImGui::IsItemFocused()) v.face = mix(v.face, 0xffffff, 0.1f);
    if (ImGui::IsItemActive()) v.top = v.face;
    if (state == Pad::Hint) {
        rect(b, theme_.lit.top, 4.0f);
        bevel({b.x + 5.0f, b.y + 5.0f, b.w - 10.0f, b.h - 10.0f}, v, 3.0f);
    } else {
        bevel(b, v, 4.0f);
    }
    if (chosen)  // the part the section and mute keys are about
        draw_->AddRect(at(b.x + 4.0f, b.y + 4.0f), at(b.x + b.w - 4.0f, b.y + b.h - 7.0f), colour(0xffffff, 0.85f), 3.0f * scale_, 0, 2.0f * scale_);
    return clicked;
}

void Hardware::led(const Box& b, bool on)
{
    rect({b.x - 2.0f, b.y - 2.0f, b.w + 4.0f, b.h + 4.0f}, kShell, b.h * 0.5f + 2.0f);
    rect(b, on ? 0xff3b1f : 0x5a1d14, b.h * 0.5f);
}

bool Hardware::input(const char* id, const Box& b, char* buffer, size_t size, float textSize, bool focus, bool search)
{
    rect(b, kShell, 4.0f);
    rect({b.x + 6.0f, b.y + 6.0f, b.w - 12.0f, b.h - 12.0f}, theme_.lcd, 1.0f);
    const float px = textSize * set_.faces[static_cast<size_t>(TextKind::Lcd)].scale * scale_;
    const float dpi = ImGui::GetStyle().FontScaleDpi;  // ImGui multiplies by it again
    ImGui::PushFont(fonts_.font(set_, TextKind::Lcd), px / (dpi > 0.0f ? dpi : 1.0f));
    for (const ImGuiCol c : {ImGuiCol_FrameBg, ImGuiCol_NavCursor}) ImGui::PushStyleColor(c, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, colour(theme_.lcdText));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, colour(theme_.lcdText));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, colour(theme_.lcdText, 0.25f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::SetCursorScreenPos({at(b.x + 20.0f, 0.0f).x, at(0.0f, b.y + b.h * 0.5f).y - ImGui::GetFontSize() * 0.5f});
    ImGui::SetNextItemWidth((b.w - 40.0f) * scale_);
    if (focus) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText(id, buffer, size, ImGuiInputTextFlags_EnterReturnsTrue |
                                                              (search ? ImGuiInputTextFlags_EscapeClearsAll : ImGuiInputTextFlags_AutoSelectAll));
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
    ImGui::PopFont();
    return enter;
}

void Hardware::swatch(const Box& b, const Theme& t)
{
    rect(b, 0x000000, 4.0f);
    rect({b.x + 1.0f, b.y + 1.0f, b.w - 2.0f, b.h - 2.0f}, t.body, 4.0f);
    if (t.wood)
        for (const float x : {b.x + 1.0f, b.x + b.w - 7.0f}) rect({x, b.y + 1.0f, 6.0f, b.h - 2.0f}, 0x6b3f20, 2.0f);
    const float w = (b.w - 40.0f) / 4.0f;
    rect({b.x + 14.0f, b.y + 10.0f, b.w - 28.0f, 14.0f}, t.lcd, 2.0f);
    rect({b.x + 14.0f, b.y + 30.0f, b.w - 28.0f, b.h - 40.0f}, t.well, 2.0f);
    const float h = (b.h - 50.0f) / 2.0f;
    for (int i = 0; i < 8; ++i)
        rect({b.x + 18.0f + static_cast<float>(i % 4) * (w + 1.5f), b.y + 33.0f + static_cast<float>(i / 4) * (h + 3.0f), w - 1.0f, h},
             i == 1 || i == 6 ? t.lit.face : t.pad.face, 1.5f);
}

}  // namespace sinter::ui
