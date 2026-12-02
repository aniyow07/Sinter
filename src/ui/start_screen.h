#pragma once

// StartScreen: continue the last project, start a new one, open, rename or delete one.

#include "project/project_store.h"
#include "session/project_session.h"
#include "ui/hardware.h"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace sinter::ui {

class StartScreen {
public:
    enum class Action { None, OpenedProject, Library, Settings };

    void show() { listed_ = false; }  // read the project list again
    Action draw(Hardware& hw, session::ProjectSession& projects);

private:
    enum class Panel { None, More, Rename, Delete };
    void drawPanel(Hardware& hw, session::ProjectSession& projects);
    const project::ProjectStore::Entry* selected() const;
    void refresh(const session::ProjectSession& projects);

    std::vector<project::ProjectStore::Entry> list_;
    bool listed_ = false;
    int page_ = 0;
    Panel panel_ = Panel::None;  // what the row of `file_` shows instead of its name
    std::filesystem::path file_;
    std::array<char, 128> name_{};
    bool focus_ = false;
};

// "today", "yesterday", "5 days ago" or a date.
std::string dayLabel(std::filesystem::file_time_type changed);

}  // namespace sinter::ui
