#include "ui/start_screen.h"

#include "ui/layout.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace sinter::ui {

namespace {
constexpr int kRows = 5;
constexpr float kRowHeight = 96.0f, kRowGap = 12.0f;
constexpr float kListY = 116.0f;
}  // namespace

std::string dayLabel(std::filesystem::file_time_type changed)
{
    using namespace std::chrono;
    const auto when = clock_cast<system_clock>(changed);
    const auto local = [](system_clock::time_point t) {
        return floor<days>(current_zone()->to_local(t));
    };
    try {
        const auto ago = (local(system_clock::now()) - local(when)).count();
        if (ago <= 0) return "today";
        if (ago == 1) return "yesterday";
        if (ago < 7) return std::to_string(ago) + " days ago";
        const year_month_day d{local(when)};
        char text[16];
        std::snprintf(text, sizeof(text), "%04d-%02u-%02u", static_cast<int>(d.year()), static_cast<unsigned>(d.month()),
                      static_cast<unsigned>(d.day()));
        return text;
    } catch (const std::exception&) {
        return {};  // no time zone data
    }
}

void StartScreen::refresh(const session::ProjectSession& projects)
{
    list_ = projects.list();
    listed_ = true;
    const int pages = std::max(1, (static_cast<int>(list_.size()) + kRows - 1) / kRows);
    page_ = std::clamp(page_, 0, pages - 1);
}

const project::ProjectStore::Entry* StartScreen::selected() const
{
    for (const auto& e : shown_)
        if (e.file == file_) return &e;
    return nullptr;
}

StartScreen::Action StartScreen::draw(Hardware& hw, session::ProjectSession& projects)
{
    if (!listed_) refresh(projects);
    Action action = Action::None;
    const Theme& t = hw.theme();

    hw.logo(Hardware::kLeft, 72.0f, 110.0f);
    const auto last = std::find_if(list_.begin(), list_.end(), [](const auto& e) { return e.error.empty(); });
    const bool open = projects.isOpen(), any = open || last != list_.end();
    if (naming_) {
        action = drawNaming(hw, projects);
    } else {
        hw.screen({Hardware::kLeft, 232.0f, 420.0f, 124.0f}, open ? "Open now" : any ? "Last project" : "No projects yet",
                  open ? projects.name() : any ? last->name : "Start a new one");
        hw.well({Hardware::kLeft, 372.0f, 420.0f, 116.0f});
        if (hw.key("continue", {Hardware::kLeft + 10.0f, 382.0f, 400.0f, 92.0f}, any ? "Continue" : "New project", 34.0f, Hardware::Key::Main)) {
            if (open) {
                action = Action::OpenedProject;  // it plays on
            } else if (any) {
                projects.open(last->file);
                if (projects.error().empty()) action = Action::OpenedProject;
            } else {
                startNaming();
            }
        }
        if (any && hw.key("new", {Hardware::kLeft, 504.0f, 420.0f, 72.0f}, "New project", 24.0f)) startNaming();
    }
    shown_ = list_;
    const std::string typed = naming_ ? project::trimmed(newName_.data()) : std::string();
    if (naming_) std::erase_if(shown_, [&](const auto& e) { return !project::nameContains(e.name, typed); });
    const int pages = std::max(1, (static_cast<int>(shown_.size()) + kRows - 1) / kRows);
    page_ = std::clamp(page_, 0, pages - 1);
    if (!projects.error().empty())
        hw.text(Hardware::kMessageLine, projects.error(), TextKind::Plain, 18.0f, t.text);

    hw.text({594.0f, 74.0f, 380.0f, 34.0f}, typed.empty() ? "Open a project" : "Projects with that name", TextKind::Plain, 24.0f, t.text);
    hw.well({594.0f, kListY, 634.0f, kRowGap + kRows * (kRowHeight + kRowGap)});
    if (shown_.empty())
        hw.text({624.0f, 140.0f, 570.0f, 60.0f}, typed.empty() ? "Your projects show up here." : "None. This name is free.", TextKind::Plain, 20.0f, t.padText);
    bool changed = false;
    for (int i = 0; i < kRows; ++i) {
        const size_t index = static_cast<size_t>(page_ * kRows + i);
        if (index >= shown_.size()) break;
        const auto& entry = shown_[index];
        const float y = 128.0f + static_cast<float>(i) * (kRowHeight + kRowGap);
        ImGui::PushID(static_cast<int>(index));
        hw.row({606.0f, y, 610.0f, kRowHeight});
        if (panel_ != Panel::None && entry.file == file_) {
            drawPanel(hw, projects);
            changed = !listed_;
            // The buttons of the open row, in the same place as its name.
        } else {
            static constexpr float kTilts[] = {1.5f, -1.3f, 0.8f, -1.1f, 1.3f};
            const bool broken = !entry.error.empty();
            if (hw.area("open", {620.0f, y + 12.0f, 492.0f, 70.0f}) && !broken) {
                projects.open(entry.file);
                if (projects.error().empty()) action = Action::OpenedProject;
            }
            if (open && entry.file == projects.file()) hw.led({1096.0f, y + 40.0f, 12.0f, 12.0f}, true);  // the open one
            hw.nameLabel({624.0f, y + 24.0f, 296.0f, 46.0f}, entry.name, 24.0f, kTilts[i], true);
            if (broken) {
                hw.text({936.0f, y + 12.0f, 176.0f, 34.0f}, "Cannot open", TextKind::Plain, 18.0f, t.padText);
                hw.text({936.0f, y + 46.0f, 176.0f, 34.0f}, entry.error, TextKind::Plain, 14.0f, t.padText);
            } else {
                hw.text({936.0f, y + 14.0f, 176.0f, 34.0f}, std::to_string(entry.parts) + (entry.parts == 1 ? " part" : " parts"),
                        TextKind::Plain, 18.0f, t.padText);
                hw.text({936.0f, y + 46.0f, 176.0f, 34.0f}, dayLabel(entry.changed), TextKind::Plain, 18.0f, t.padText);
            }
            if (!naming_ && hw.key("more", {1122.0f, y + 22.0f, 80.0f, 46.0f}, "More", 18.0f)) {
                file_ = entry.file;
                panel_ = Panel::More;
            }
        }
        ImGui::PopID();
        if (changed) break;  // the list is out of date: drawn again next frame
    }
    if (pages > 1) {
        constexpr float kWidth = 110.0f, kHeight = 36.0f, kX = Hardware::kRight - kWidth, kY = kListY - layout::kNearRow - kHeight;
        const bool newer = page_ > 0, older = page_ + 1 < pages;
        if (hw.key("back", {kX - layout::kNear - kWidth, kY, kWidth, kHeight}, "Newer", 18.0f, Hardware::Key::Plain, newer)) --page_;
        if (hw.key("forward", {kX, kY, kWidth, kHeight}, "Older", 18.0f, Hardware::Key::Plain, older)) ++page_;
    }
    return action;
}

void StartScreen::startNaming()
{
    naming_ = true;
    focus_ = true;
    newName_ = {};
    panel_ = Panel::None;
    page_ = 0;
}

// In place of the keys on the left: the name, and what can be done with it.
StartScreen::Action StartScreen::drawNaming(Hardware& hw, session::ProjectSession& projects)
{
    const auto before = newName_;
    const bool enter = hw.input("##new", {Hardware::kLeft, 372.0f, 420.0f, 64.0f}, newName_.data(), newName_.size(), 26.0f, focus_);
    focus_ = false;
    if (newName_ != before) page_ = 0;
    const std::string typed = project::trimmed(newName_.data());
    const auto same = std::find_if(list_.begin(), list_.end(), [&](const auto& e) { return e.error.empty() && project::sameName(e.name, typed); });
    const bool taken = !typed.empty() && same != list_.end();
    const bool like = !typed.empty() && std::any_of(list_.begin(), list_.end(), [&](const auto& e) { return project::nameContains(e.name, typed); });
    hw.screen({Hardware::kLeft, 232.0f, 420.0f, 124.0f}, "New project",
              typed.empty() ? "Type its name" : taken ? "You already have it" : like ? "You have some like it" : "The name is free");

    // A name already in use opens that project; a second one by that name has its own key.
    const bool main = hw.key("make", {Hardware::kLeft, 452.0f, 420.0f, 72.0f}, taken ? "Open it" : "Create", 28.0f, Hardware::Key::Main);
    const bool another = taken && hw.key("another", {Hardware::kLeft + 214.0f, 536.0f, 206.0f, 56.0f}, "Make another", 20.0f);
    if (hw.key("cancel", {Hardware::kLeft, 536.0f, 206.0f, 56.0f}, "Cancel", 20.0f) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        naming_ = false;
        return Action::None;
    }
    if (typed.empty() || !(main || enter || another)) return Action::None;
    if (taken && !another) projects.open(same->file);
    else projects.createEmpty(typed);
    return projects.error().empty() ? Action::OpenedProject : Action::None;
}

void StartScreen::drawPanel(Hardware& hw, session::ProjectSession& projects)
{
    const auto* entry = selected();
    if (!entry) return;
    const ptrdiff_t row = (entry - shown_.data()) - static_cast<ptrdiff_t>(page_) * kRows;
    const float y = 128.0f + static_cast<float>(row) * (kRowHeight + kRowGap) + 22.0f;
    const Box close{1122.0f, y, 80.0f, 46.0f};
    if (panel_ == Panel::More) {
        hw.nameLabel({624.0f, y + 2.0f, 220.0f, 46.0f}, entry->name, 24.0f, 0.0f, true);
        if (hw.key("rename", {858.0f, y, 110.0f, 46.0f}, "Rename", 18.0f) && entry->error.empty()) {
            std::snprintf(name_.data(), name_.size(), "%s", entry->name.c_str());
            panel_ = Panel::Rename;
            focus_ = true;
        }
        if (hw.key("delete", {980.0f, y, 110.0f, 46.0f}, "Delete", 18.0f, Hardware::Key::Warn)) panel_ = Panel::Delete;
        if (hw.key("close", close, "Close", 18.0f)) panel_ = Panel::None;
    } else if (panel_ == Panel::Rename) {
        const bool enter = hw.input("##name", {624.0f, y, 360.0f, 48.0f}, name_.data(), name_.size(), 24.0f, focus_);
        focus_ = false;
        if ((hw.key("ok", {1002.0f, y, 108.0f, 46.0f}, "Rename", 18.0f, Hardware::Key::Main) || enter) && name_[0] != '\0') {
            projects.rename(entry->file, name_.data());
            panel_ = Panel::None;
            listed_ = false;
        } else if (hw.key("close", close, "Cancel", 18.0f) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            panel_ = Panel::None;
        }
    } else {
        hw.text({624.0f, y - 12.0f, 360.0f, 34.0f}, "Delete \"" + entry->name + "\"?", TextKind::Plain, 20.0f, hw.theme().padText);
        hw.text({624.0f, y + 22.0f, 360.0f, 34.0f}, "It goes to the recycle bin. Your songs stay.", TextKind::Plain, 16.0f,
                hw.theme().padText);
        if (hw.key("yes", {1002.0f, y, 108.0f, 46.0f}, "Delete", 18.0f, Hardware::Key::Warn)) {
            projects.remove(entry->file);
            panel_ = Panel::None;
            listed_ = false;
        } else if (hw.key("close", close, "Cancel", 18.0f)) {
            panel_ = Panel::None;
        }
    }
}

}  // namespace sinter::ui
