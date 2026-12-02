#include "ui/start_screen.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace sinter::ui {

namespace {
constexpr int kRows = 5;
constexpr float kRowHeight = 96.0f, kRowGap = 12.0f;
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
    for (const auto& e : list_)
        if (e.file == file_) return &e;
    return nullptr;
}

StartScreen::Action StartScreen::draw(Hardware& hw, session::ProjectSession& projects)
{
    if (!listed_) refresh(projects);
    Action action = Action::None;
    const Theme& t = hw.theme();

    hw.logo(76.0f, 72.0f, 110.0f);
    const auto last = std::find_if(list_.begin(), list_.end(), [](const auto& e) { return e.error.empty(); });
    const bool any = last != list_.end();
    hw.screen({76.0f, 232.0f, 400.0f, 124.0f}, any ? "Last project" : "No projects yet", any ? last->name : "Start a new one");
    hw.well({66.0f, 382.0f, 420.0f, 116.0f});
    if (hw.key("continue", {76.0f, 392.0f, 400.0f, 92.0f}, any ? "Continue" : "New project", 34.0f, Hardware::Key::Main)) {
        if (any) projects.open(last->file);
        else projects.createEmpty();
        if (projects.error().empty()) action = Action::OpenedProject;
    }
    if (any && hw.key("new", {66.0f, 528.0f, 202.0f, 72.0f}, "New project", 22.0f)) {
        projects.createEmpty();
        if (projects.error().empty()) action = Action::OpenedProject;
    }
    if (hw.key("library", {284.0f, 528.0f, 202.0f, 72.0f}, "Song library", 22.0f)) action = Action::Library;
    if (hw.key("settings", {66.0f, 620.0f, 202.0f, 56.0f}, "Settings", 20.0f)) action = Action::Settings;
    if (!projects.error().empty())
        hw.text({76.0f, 696.0f, 1128.0f, 30.0f}, projects.error(), TextKind::Plain, 18.0f, t.text);

    hw.text({580.0f, 70.0f, 400.0f, 34.0f}, "Open a project", TextKind::Plain, 24.0f, t.text);
    hw.well({570.0f, 116.0f, 634.0f, kRowGap + kRows * (kRowHeight + kRowGap)});
    if (list_.empty())
        hw.text({600.0f, 140.0f, 570.0f, 60.0f}, "Your projects show up here.", TextKind::Plain, 20.0f, t.padText);
    bool changed = false;
    for (int i = 0; i < kRows; ++i) {
        const size_t index = static_cast<size_t>(page_ * kRows + i);
        if (index >= list_.size()) break;
        const auto& entry = list_[index];
        const float y = 128.0f + static_cast<float>(i) * (kRowHeight + kRowGap);
        ImGui::PushID(static_cast<int>(index));
        hw.row({582.0f, y, 610.0f, kRowHeight});
        if (panel_ != Panel::None && entry.file == file_) {
            drawPanel(hw, projects);
            changed = !listed_;
            // The buttons of the open row, in the same place as its name.
        } else {
            static constexpr float kTilts[] = {1.5f, -1.3f, 0.8f, -1.1f, 1.3f};
            const bool broken = !entry.error.empty();
            if (hw.area("open", {596.0f, y + 12.0f, 492.0f, 70.0f}) && !broken) {
                projects.open(entry.file);
                if (projects.error().empty()) action = Action::OpenedProject;
            }
            hw.nameLabel({600.0f, y + 24.0f, 296.0f, 46.0f}, entry.name, 24.0f, kTilts[i], true);
            if (broken) {
                hw.text({912.0f, y + 12.0f, 176.0f, 34.0f}, "Cannot open", TextKind::Plain, 18.0f, t.padText);
                hw.text({912.0f, y + 46.0f, 176.0f, 34.0f}, entry.error, TextKind::Plain, 14.0f, t.padText);
            } else {
                hw.text({912.0f, y + 14.0f, 176.0f, 34.0f}, std::to_string(entry.parts) + (entry.parts == 1 ? " part" : " parts"),
                        TextKind::Plain, 18.0f, t.padText);
                hw.text({912.0f, y + 46.0f, 176.0f, 34.0f}, dayLabel(entry.changed), TextKind::Plain, 18.0f, t.padText);
            }
            if (hw.key("more", {1098.0f, y + 22.0f, 80.0f, 46.0f}, "More", 18.0f)) {
                file_ = entry.file;
                panel_ = Panel::More;
            }
        }
        ImGui::PopID();
        if (changed) break;  // the list is out of date: drawn again next frame
    }
    const int pages = (static_cast<int>(list_.size()) + kRows - 1) / kRows;
    if (pages > 1) {
        if (hw.key("back", {968.0f, 686.0f, 110.0f, 46.0f}, "Newer", 18.0f) && page_ > 0) --page_;
        if (hw.key("forward", {1094.0f, 686.0f, 110.0f, 46.0f}, "Older", 18.0f) && page_ + 1 < pages) ++page_;
    }
    return action;
}

void StartScreen::drawPanel(Hardware& hw, session::ProjectSession& projects)
{
    const auto* entry = selected();
    if (!entry) return;
    const ptrdiff_t row = (entry - list_.data()) - static_cast<ptrdiff_t>(page_) * kRows;
    const float y = 128.0f + static_cast<float>(row) * (kRowHeight + kRowGap) + 22.0f;
    const Box close{1098.0f, y, 80.0f, 46.0f};
    if (panel_ == Panel::More) {
        hw.nameLabel({600.0f, y + 2.0f, 220.0f, 46.0f}, entry->name, 24.0f, 0.0f, true);
        if (hw.key("rename", {834.0f, y, 110.0f, 46.0f}, "Rename", 18.0f) && entry->error.empty()) {
            std::snprintf(name_.data(), name_.size(), "%s", entry->name.c_str());
            panel_ = Panel::Rename;
            focus_ = true;
        }
        if (hw.key("delete", {956.0f, y, 110.0f, 46.0f}, "Delete", 18.0f, Hardware::Key::Warn)) panel_ = Panel::Delete;
        if (hw.key("close", close, "Close", 18.0f)) panel_ = Panel::None;
    } else if (panel_ == Panel::Rename) {
        const bool enter = hw.input("##name", {600.0f, y, 360.0f, 48.0f}, name_.data(), name_.size(), 24.0f, focus_);
        focus_ = false;
        if ((hw.key("ok", {978.0f, y, 108.0f, 46.0f}, "Rename", 18.0f, Hardware::Key::Main) || enter) && name_[0] != '\0') {
            projects.rename(entry->file, name_.data());
            panel_ = Panel::None;
            listed_ = false;
        } else if (hw.key("close", close, "Cancel", 18.0f) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            panel_ = Panel::None;
        }
    } else {
        hw.text({600.0f, y - 12.0f, 360.0f, 34.0f}, "Delete \"" + entry->name + "\"?", TextKind::Plain, 20.0f, hw.theme().padText);
        hw.text({600.0f, y + 22.0f, 360.0f, 34.0f}, "It goes to the recycle bin. Your songs stay.", TextKind::Plain, 16.0f,
                hw.theme().padText);
        if (hw.key("yes", {978.0f, y, 108.0f, 46.0f}, "Delete", 18.0f, Hardware::Key::Warn)) {
            projects.remove(entry->file);
            panel_ = Panel::None;
            listed_ = false;
        } else if (hw.key("close", close, "Cancel", 18.0f)) {
            panel_ = Panel::None;
        }
    }
}

}  // namespace sinter::ui
