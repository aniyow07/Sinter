#include "ui/hardware.h"

#include <algorithm>
#include <cmath>
#include <numbers>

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
    begin(id, Faceplate{});
}

void Hardware::begin(const char* id, const Faceplate& face)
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
    scale_ = std::min(view->Size.x / face.width, view->Size.y / face.height);
    origin_ = {std::floor(view->Pos.x + (view->Size.x - face.width * scale_) * 0.5f),
               std::floor(view->Pos.y + (view->Size.y - face.height * scale_) * 0.5f)};
    tipLine_ = face.tipLine;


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
    text(tipLine_, tip_.empty() ? message_ : tip_, TextKind::Plain, 17.0f, theme_.text);
    ImGui::End();
    draw_ = nullptr;
}

float Hardware::pixels(TextKind kind, float size) const
{
    const float bigger = kind == TextKind::Logo ? 1.0f : textSize_;
    return size * set_.faces[static_cast<size_t>(kind)].scale * bigger * scale_;
}

float Hardware::fit(std::span<const std::string_view> labels, TextKind kind, float size, float width) const
{
    ImFont* font = fonts_.font(set_, kind);
    const float px = pixels(kind, size);
    float widest = 0.0f;
    for (const auto label : labels)
        widest = std::max(widest, font->CalcTextSizeA(px, FLT_MAX, 0.0f, label.data(), label.data() + label.size()).x);
    const float room = width * scale_;
    return widest > room ? size * room / widest : size;
}

float Hardware::textWidth(std::string_view text, TextKind kind, float size) const
{
    return fonts_.font(set_, kind)->CalcTextSizeA(pixels(kind, size), FLT_MAX, 0.0f, text.data(), text.data() + text.size()).x / scale_;
}

void Hardware::header(std::string_view first, std::string_view second, float secondSize)
{
    logo(kLeft, 44.0f, 40.0f);
    for (int i = 0; i < playing_.lights; ++i) led({kLeft + 2.0f + static_cast<float>(i) * 30.0f, 96.0f, 14.0f, 14.0f}, i == playing_.lit);
    constexpr Box b = kHeaderScreen;
    panel(b);
    constexpr float line = (b.h - 24.0f) * 0.5f, left = b.x + 22.0f, y = b.y + 12.0f, all = b.w - 44.0f, words = all - kFacts - 12.0f;
    const Rgb ink = theme_.lcdText;
    text({left, y, playing_.tempo.empty() ? all : words, line}, first, TextKind::Lcd, 24.0f, ink);
    text({left, y + line, playing_.key.empty() ? all : words, line}, second, TextKind::Lcd, secondSize, ink);
    text({left + all - kFacts, y, kFacts, line}, playing_.tempo, TextKind::Lcd, 24.0f, ink, Align::Right);
    text({left + all - kFacts, y + line, kFacts, line}, playing_.key, TextKind::Lcd, 20.0f, ink, Align::Right);
}

float Hardware::eased(Ease what, float target) const
{
    float* now = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetItemID() + static_cast<ImGuiID>(what), target);
    *now += (target - *now) * std::min(1.0f, ImGui::GetIO().DeltaTime * 22.0f);
    return *now;
}

void Hardware::text(const Box& box, std::string_view text, TextKind kind, float size, Rgb c, Align align)
{
    ImFont* font = fonts_.font(set_, kind);
    float px = pixels(kind, size);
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
    panel(b);
    const float line = (b.h - 24.0f) * 0.5f;
    text({b.x + 22.0f, b.y + 9.0f, b.w - 44.0f, line}, first, TextKind::Lcd, 24.0f, theme_.lcdText);
    text({b.x + 22.0f, b.y + 9.0f + line, b.w - 44.0f, line}, second, TextKind::Lcd, 24.0f, theme_.lcdText);
}

void Hardware::panel(const Box& b)
{
    rect(b, kShell, 4.0f);
    rect({b.x + 8.0f, b.y + 8.0f, b.w - 16.0f, b.h - 16.0f}, theme_.lcd, 1.0f);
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
    const bool printed = theme_.label == Theme::Label::Printed;
    if (!printed) {
        const float t = theme_.label == Theme::Label::Tape ? tilt : 0.0f;
        draw_->AddQuadFilled(at(b.x, b.y + t), at(b.x + b.w, b.y - t), at(b.x + b.w, b.y + b.h - t), at(b.x, b.y + b.h + t),
                             colour(theme_.labelFace));
    }
    const Rgb ink = printed && onRow ? theme_.padText : theme_.labelText;
    // A long name takes two lines where there is room for them.
    const auto width = [&](std::string_view s, float at) { return textWidth(s, TextKind::Name, at); };
    const float room = b.w - 2.0f * pad;
    const float two = std::min(size, 17.0f);
    if (b.h >= 44.0f && width(name, size) > room) {
        size_t cut = std::string_view::npos;
        for (size_t i = name.find(' '); i != std::string_view::npos; i = name.find(' ', i + 1))
            if (width(name.substr(0, i), two) <= room) cut = i;
        if (cut != std::string_view::npos) {
            const float line = (b.h - 4.0f) * 0.5f;
            text({b.x + pad, b.y + 2.0f, room, line}, name.substr(0, cut), TextKind::Name, two, ink);
            text({b.x + pad, b.y + 2.0f + line, room, line}, name.substr(cut + 1), TextKind::Name, two, ink);
            return;
        }
    }
    text({b.x + pad, b.y, room, b.h}, name, TextKind::Name, size, ink);
}

bool Hardware::area(const char* id, const Box& b)
{
    ImGui::SetCursorScreenPos(at(b.x, b.y));
    return ImGui::InvisibleButton(id, {b.w * scale_, b.h * scale_});
}

Rgb Hardware::face(const Box& b, Key kind, bool live)
{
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
    if (!live) ink = mix(face, ink, 0.35f);
    const bool hovered = live && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
    face = mix(face, 0xffffff, 0.12f * eased(Ease::Hover, hovered ? 1.0f : 0.0f));
    const float down = 3.0f * eased(Ease::Down, live && ImGui::IsItemActive() ? 1.0f : 0.0f);  // sinks into the faceplate
    rect({b.x, b.y + 4.0f, b.w, b.h}, edge, 4.0f);
    rect({b.x, b.y + down, b.w, b.h}, mix(face, 0xffffff, 0.35f), 4.0f);
    rect({b.x, b.y + down + 1.0f, b.w, b.h - 1.0f}, face, 4.0f);
    keyDown_ = down;
    return ink;
}

bool Hardware::key(const char* id, const Box& b, std::string_view label, float size, Key kind, bool live)
{
    const bool clicked = area(id, b);
    const Rgb ink = face(b, kind, live);
    const float margin = keyMargin(b.w);
    text({b.x + margin * 0.5f, b.y + keyDown_, b.w - margin, b.h}, label, TextKind::Plain, size, ink, Align::Centre);
    return live && clicked;
}

bool Hardware::iconKey(const char* id, const Box& b, Icon icon, Key kind, bool live)
{
    const bool clicked = area(id, b);
    const Rgb ink = face(b, kind, live);
    const float x = b.x + b.w * 0.5f, y = b.y + b.h * 0.5f + keyDown_, r = 9.0f;
    const ImU32 c = colour(ink);
    switch (icon) {
    case Icon::Play: draw_->AddTriangleFilled(at(x - r * 0.8f, y - r), at(x - r * 0.8f, y + r), at(x + r, y), c); break;
    case Icon::Stop: draw_->AddRectFilled(at(x - r * 0.85f, y - r * 0.85f), at(x + r * 0.85f, y + r * 0.85f), c); break;
    case Icon::Record: draw_->AddCircleFilled(at(x, y), r * scale_, c); break;
    case Icon::Help: text(Box{b.x, b.y + keyDown_, b.w, b.h}, "?", TextKind::Plain, 24.0f, ink, Align::Centre); break;
    case Icon::Settings: {  // the outline of a cogwheel
        const auto on = [&](float angle, float radius) { return at(x + std::cos(angle) * radius, y + std::sin(angle) * radius); };
        draw_->PathClear();
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * std::numbers::pi_v<float> / 4.0f;
            draw_->PathLineTo(on(a - 0.27f, 8.4f));
            draw_->PathLineTo(on(a - 0.17f, 11.4f));
            draw_->PathLineTo(on(a + 0.17f, 11.4f));
            draw_->PathLineTo(on(a + 0.27f, 8.4f));
        }
        draw_->PathStroke(c, ImDrawFlags_Closed, 2.2f * scale_);
        draw_->AddCircle(at(x, y), 3.6f * scale_, c, 0, 2.2f * scale_);
        break;
    }
    case Icon::Locked:
    case Icon::Unlocked: {  // a padlock; open, its bow stands up and to the side
        const bool open = icon == Icon::Unlocked;
        const float left = open ? x - 1.0f : x - 3.8f, top = open ? y - 5.0f : y - 3.5f, bow = 3.8f, pi = std::numbers::pi_v<float>;
        draw_->AddRectFilled(at(x - 6.5f, y - 0.5f), at(x + 6.5f, y + 8.5f), c, 1.5f * scale_);
        draw_->PathClear();
        draw_->PathLineTo(at(left, y));
        draw_->PathArcTo(at(left + bow, top), bow * scale_, pi, 2.0f * pi);
        draw_->PathLineTo(at(left + 2.0f * bow, open ? top + 2.0f : y));
        draw_->PathStroke(c, 0, 2.2f * scale_);
        break;
    }
    case Icon::Undo:
    case Icon::Redo: {  // an arrow that curves back
        const float side = icon == Icon::Undo ? -1.0f : 1.0f;
        draw_->PathClear();
        draw_->PathLineTo(at(x - side * 8.0f, y + 8.0f));
        draw_->PathBezierCubicCurveTo(at(x - side * 12.0f, y - 8.0f), at(x - side * 2.0f, y - 6.0f), at(x + side * 5.0f, y - 4.0f));
        draw_->PathStroke(c, 0, 3.0f * scale_);
        const ImVec2 tip = at(x + side * 12.0f, y - 3.0f), top = at(x + side * 3.0f, y - 11.0f), low = at(x + side * 3.0f, y + 5.0f);
        if (side > 0.0f) draw_->AddTriangleFilled(top, tip, low, c);
        else draw_->AddTriangleFilled(top, low, tip, c);
        break;
    }
    case Icon::Detach:
    case Icon::Attach: {  // a window, with an arrow out of it or into it
        const float t = 2.0f * scale_;
        draw_->AddRect(at(x - 9.0f, y - 4.0f), at(x + 4.0f, y + 9.0f), c, 0.0f, 0, t);
        const bool out = icon == Icon::Detach;
        const ImVec2 from = at(out ? x - 1.0f : x + 9.0f, out ? y + 1.0f : y - 9.0f), to = at(out ? x + 9.0f : x - 1.0f, out ? y - 9.0f : y + 1.0f);
        draw_->AddLine(from, to, c, t);
        const ImVec2 head = to;
        const float d = 6.0f * scale_ * (out ? 1.0f : -1.0f);
        draw_->AddLine(head, {head.x - d, head.y}, c, t);
        draw_->AddLine(head, {head.x, head.y + d}, c, t);
        break;
    }
    }
    return live && clicked;
}

void Hardware::tip(std::string_view text)
{
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) return;
    tip_.clear();
    for (const char c : text) {
        if (c == '\n') tip_ += "   ";
        else tip_ += c;
    }
}

void Hardware::message(std::string_view text) { message_ = text; }

void Hardware::openList(const char* id) { ImGui::OpenPopup(id); }

bool Hardware::beginList(const char* id, const Box& b)
{
    ImGui::SetNextWindowPos(at(b.x, b.y));
    ImGui::SetNextWindowSize({b.w * scale_, b.h * scale_});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    const bool open = ImGui::BeginPopup(id, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) return false;
    under_ = draw_;
    draw_ = ImGui::GetWindowDrawList();
    well(b);
    return true;
}

void Hardware::endList()
{
    ImGui::EndPopup();
    draw_ = under_;
}

void Hardware::meter(const Box& b, float level)
{
    constexpr int kSteps = 16;
    constexpr float kLowDb = -42.0f, kGap = 2.0f;
    const float db = 20.0f * std::log10(std::max(level, 1e-6f));
    const int lit = static_cast<int>(std::lround(std::clamp(1.0f - db / kLowDb, 0.0f, 1.0f) * kSteps));
    const float h = (b.h + kGap) / kSteps - kGap;
    for (int i = 0; i < kSteps; ++i) {  // from the bottom
        const Rgb on = i >= kSteps - 2 ? theme_.warn : theme_.lit.face;
        rect({b.x, b.y + b.h - static_cast<float>(i + 1) * (h + kGap) + kGap, b.w, h}, i < lit ? on : kShell, 0.0f);
    }
}

void Hardware::progress(const Box& b, float part) { progress(b, part, theme_.lit.face); }

void Hardware::progress(const Box& b, float part, Rgb c)
{
    rect(b, kShell, 2.0f);
    if (part > 0.0f) rect({b.x, b.y, b.w * std::min(part, 1.0f), b.h}, c, 2.0f);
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

void Hardware::strip(const Box& b, float part)
{
    progress({b.x, b.y + b.h * 0.5f - 3.0f, b.w, 6.0f}, part, 0xffffff);
    const float x = b.x + b.w * std::clamp(part, 0.0f, 1.0f), y = b.y + b.h * 0.5f - 9.0f;
    rect({x - 8.0f, y + 2.0f, 16.0f, 18.0f}, 0x0c0d0d, 3.0f);
    rect({x - 8.0f, y, 16.0f, 18.0f}, 0x2b2e2f, 3.0f);
    rect({x - 1.5f, y, 3.0f, 18.0f}, 0xffffff, 0.0f);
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

bool Hardware::knob(const char* id, const Box& b, float& value)
{
    area(id, b);
    const float before = value;
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        value = 0.0f;
    } else if (ImGui::IsItemActive() && io.MouseClickedLastCount[ImGuiMouseButton_Left] < 2) {
        // Where the drag has taken it, kept apart from the value: else the catch in the middle
        // would swallow every small move.
        ImGuiStorage* storage = ImGui::GetStateStorage();
        const ImGuiID item = ImGui::GetItemID();
        float raw = ImGui::IsItemActivated() ? value : storage->GetFloat(item, value);
        raw = std::clamp(raw + (io.MouseDelta.x - io.MouseDelta.y) / (150.0f * scale_), -1.0f, 1.0f);
        storage->SetFloat(item, raw);
        value = std::abs(raw) < 0.04f ? 0.0f : raw;  // the middle catches it: off
    }
    const float radius = std::min(b.w, b.h) * 0.5f - 6.0f;
    const ImVec2 middle = at(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    const float r = radius * scale_;
    // The scale around it: a tick at each end and in the middle.
    for (const float t : {-1.0f, 0.0f, 1.0f}) {
        const float a = (t * 135.0f - 90.0f) * std::numbers::pi_v<float> / 180.0f;
        draw_->AddLine({middle.x + std::cos(a) * (r + 2.0f * scale_), middle.y + std::sin(a) * (r + 2.0f * scale_)},
                       {middle.x + std::cos(a) * (r + 6.0f * scale_), middle.y + std::sin(a) * (r + 6.0f * scale_)}, colour(theme_.text, 0.6f),
                       1.5f * scale_);
    }
    draw_->AddCircleFilled({middle.x, middle.y + 3.0f * scale_}, r, colour(0x0c0d0d));
    draw_->AddCircleFilled(middle, r, colour(0x2b2e2f));
    draw_->AddCircle(middle, r - 1.0f * scale_, colour(0xffffff, 0.12f), 0, 1.0f * scale_);
    const float a = (value * 135.0f - 90.0f) * std::numbers::pi_v<float> / 180.0f;
    draw_->AddLine({middle.x + std::cos(a) * r * 0.25f, middle.y + std::sin(a) * r * 0.25f},
                   {middle.x + std::cos(a) * (r - 3.0f * scale_), middle.y + std::sin(a) * (r - 3.0f * scale_)},
                   colour(value != 0.0f ? theme_.lit.face : 0xffffff), 3.0f * scale_);
    return value != before;
}

bool Hardware::pad(const char* id, const Box& b, Pad state, bool chosen)
{
    if (state == Pad::None) {
        rect(b, theme_.none, 4.0f);
        return false;
    }
    const bool clicked = area(id, b);
    const auto blend = [](const Bevel& x, const Bevel& y, float t) { return Bevel{mix(x.top, y.top, t), mix(x.face, y.face, t), mix(x.bottom, y.bottom, t)}; };
    Bevel v = blend(theme_.pad, theme_.lit, eased(Ease::Lit, state == Pad::On ? 1.0f : 0.0f));
    if (state == Pad::Waiting) v = {mix(theme_.waiting, 0xffffff, 0.2f), theme_.waiting, mix(theme_.waiting, 0x000000, 0.35f)};
    if (state == Pad::Muted) v = blend(theme_.pad, theme_.lit, 0.35f);
    v.face = mix(v.face, 0xffffff, 0.1f * eased(Ease::Hover, ImGui::IsItemHovered() || ImGui::IsItemFocused() ? 1.0f : 0.0f));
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

void Hardware::wave(const Box& b, std::span<const float> heights, Rgb ink, float played)
{
    if (heights.empty()) return;
    const float step = b.w / static_cast<float>(heights.size()), middle = b.y + b.h * 0.5f;
    for (size_t i = 0; i < heights.size(); ++i) {
        const float half = std::max(1.0f, heights[i] * b.h * 0.5f), x = b.x + static_cast<float>(i) * step;
        const bool done = static_cast<float>(i) + 0.5f < played * static_cast<float>(heights.size());
        draw_->AddRectFilled(at(x, middle - half), at(x + std::max(1.0f, step - 1.0f), middle + half), colour(ink, done ? 0.85f : 0.35f));
    }
}

void Hardware::led(const Box& b, bool on)
{
    rect({b.x - 2.0f, b.y - 2.0f, b.w + 4.0f, b.h + 4.0f}, kShell, b.h * 0.5f + 2.0f);
    rect(b, on ? 0xff3b1f : 0x5a1d14, b.h * 0.5f);
}

void Hardware::lamp(const Box& b, Rgb c)
{
    rect({b.x - 2.0f, b.y - 2.0f, b.w + 4.0f, b.h + 4.0f}, kShell, b.h * 0.5f + 2.0f);
    rect(b, c, b.h * 0.5f);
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
