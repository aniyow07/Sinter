#include "ui/song_list_view.h"

#include "ui/layout.h"

#include <algorithm>
#include <ctime>

namespace sinter::ui {

namespace {

constexpr float kGap = layout::kNear, kHeading = 38.0f, kBarWidth = 18.0f;

const char* sortName(library::SongSort s)
{
    switch (s) {
    case library::SongSort::Newest: return "Sort: newest";
    case library::SongSort::Name: return "Sort: name";
    case library::SongSort::Tempo: return "Sort: tempo";
    case library::SongSort::Key: return "Sort: key";
    case library::SongSort::Match: return "Sort: best match";
    }
    return "";
}

}  // namespace

// Text only arrives once the box has the keyboard, so the first letter is kept and handed over.
void SongListView::followTyping()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    for (int k = 0; k < 26; ++k)
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_A + k), false)) typed_ = static_cast<char>('a' + k);
    for (int k = 0; k < 10; ++k)
        if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + k), false)) typed_ = static_cast<char>('0' + k);
    if (typed_ != '\0') focus_ = true;
}

void SongListView::fitLamp(Hardware& hw, const Box& b, double fit)
{
    if (fit >= 0.0) hw.lamp(b, fit >= library::kFitsWell ? kFitGood : fit >= library::kFitsOkay ? kFitFair : kFitPoor);
}

library::SongSort SongListView::sort() const
{
    return sort_ == library::SongSort::Match && !match_ ? library::SongSort::Newest : sort_;
}

void SongListView::drawBar(Hardware& hw, float x, float y, float w, bool match)
{
    match_ = match;
    if (ImGui::GetFrameCount() != frame_ + 1) focus_ = true;
    frame_ = ImGui::GetFrameCount();
    followTyping();
    const float sortWidth = 190.0f, clearWidth = 96.0f;
    const float boxWidth = w - sortWidth - clearWidth - 2.0f * kGap;
    const std::string before = search_.data();
    hw.input("##search", {x, y, boxWidth, kBarHeight}, search_.data(), search_.size(), 24.0f, focus_, true);
    focus_ = false;
    if (ImGui::IsItemActive() && typed_ != '\0') {
        ImGui::GetIO().AddInputCharacter(static_cast<unsigned char>(typed_));
        typed_ = '\0';
    }
    if (!searching()) {
        const Rgb ink = hw.theme().lcdText;
        hw.text({x + 24.0f, y, boxWidth - 48.0f, kBarHeight}, "Search a song, key or tempo", TextKind::Lcd, 22.0f, ink);
    }
    if (hw.key("clear", {x + boxWidth + kGap, y, clearWidth, kBarHeight - layout::kKeyEdge}, "Clear", 18.0f)) search_.fill('\0');
    if (hw.key("sort", {x + w - sortWidth, y, sortWidth, kBarHeight - layout::kKeyEdge}, sortName(sort()), 18.0f)) {
        sort_ = static_cast<library::SongSort>((static_cast<int>(sort()) + 1) % (match ? 5 : 4));
        scroll_ = 0.0f;
    }
    if (before != search_.data()) scroll_ = 0.0f;
}

void SongListView::drawList(Hardware& hw, const Box& well, std::span<const library::ListedSong> songs,
                            const std::function<float(size_t)>& height, const std::function<void(size_t, const Box&)>& row)
{
    const Theme& t = hw.theme();
    const auto groups = library::groupSongs(songs, sort(), search_.data(), static_cast<std::int64_t>(std::time(nullptr)));
    const auto open = [&](const library::SongGroup& g) { return searching() || !folded_.contains(g.title); };  // a search shows all it finds

    float total = kGap;
    for (const auto& g : groups) {
        if (!g.title.empty()) total += kHeading + kGap;
        if (open(g))
            for (const size_t i : g.songs) total += height(i) + kGap;
    }
    const float most = std::max(0.0f, total - well.h);
    if (ImGui::IsWindowHovered()) scroll_ -= ImGui::GetIO().MouseWheel * 3.0f * (kRowHeight + kGap);
    scroll_ = std::clamp(scroll_, 0.0f, most);

    hw.well(well);
    if (groups.empty() && !songs.empty())
        hw.text({well.x + 30.0f, well.y + 20.0f, well.w - 60.0f, 40.0f}, "No song fits that search.", TextKind::Plain, 22.0f, t.padText);

    ImGui::PushClipRect(hw.at(well.x, well.y), hw.at(well.x + well.w, well.y + well.h), true);
    const float width = well.w - 2.0f * kGap - (most > 0.0f ? kBarWidth + kGap : 0.0f);
    float y = well.y + kGap - scroll_;
    const auto visible = [&](float h) { return y + h > well.y && y < well.y + well.h; };
    for (const auto& g : groups) {
        if (!g.title.empty()) {
            if (visible(kHeading)) {
                ImGui::PushID(g.title.c_str());
                const Box b{well.x + kGap, y, width, kHeading};
                if (hw.area("fold", b) && !searching()) {
                    if (!folded_.erase(g.title)) folded_.insert(g.title);
                }
                hw.text({b.x + 12.0f, b.y, 30.0f, b.h}, open(g) ? "-" : "+", TextKind::Plain, 22.0f, t.padText);
                hw.text({b.x + 38.0f, b.y, 500.0f, b.h}, g.title + "  (" + std::to_string(g.songs.size()) + ")", TextKind::Plain, 20.0f,
                        t.padText);
                ImGui::PopID();
            }
            y += kHeading + kGap;
        }
        if (!open(g)) continue;
        for (const size_t i : g.songs) {
            const float h = height(i);
            if (visible(h)) row(i, {well.x + kGap, y, width, h});
            y += h + kGap;
        }
    }
    ImGui::PopClipRect();

    if (most > 0.0f) {  // the scroll bar
        const float track = well.h - 2.0f * kGap, length = std::max(50.0f, track * well.h / total), room = track - length;
        const float x = well.x + well.w - kGap - kBarWidth;
        hw.area("scroll", {x, well.y + kGap, kBarWidth, track});
        const float mouse = (ImGui::GetMousePos().y - hw.at(0.0f, well.y + kGap).y) / hw.scale();
        const float top = scroll_ / most * room;
        if (ImGui::IsItemActivated()) grab_ = mouse >= top && mouse <= top + length ? mouse - top : length * 0.5f;
        if (ImGui::IsItemActive()) scroll_ = std::clamp((mouse - grab_) / room, 0.0f, 1.0f) * most;
        hw.row({x, well.y + kGap + scroll_ / most * room, kBarWidth, length});
    }
}

}  // namespace sinter::ui
