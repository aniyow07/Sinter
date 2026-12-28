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
    enum class Action { None, OpenedProject };

    void show()  // read the project list again
    {
        listed_ = false;
        naming_ = false;
    }
    Action draw(Hardware& hw, session::ProjectSession& projects);
    bool typing() const { return naming_ || panel_ == Panel::Rename; }  // a name: Esc stops that

private:
    enum class Panel { None, More, Rename, Delete };
    void startNaming();
    Action drawNaming(Hardware& hw, session::ProjectSession& projects);
    void drawPanel(Hardware& hw, session::ProjectSession& projects);
    const project::ProjectStore::Entry* selected() const;
    void refresh(const session::ProjectSession& projects);

    std::vector<project::ProjectStore::Entry> list_;
    std::vector<project::ProjectStore::Entry> shown_;  // all, or those whose name matches the one typed
    bool listed_ = false;
    bool naming_ = false;  // a new project is asked for: its name, next to the projects like it
    std::array<char, 80> newName_{};
    int page_ = 0;
    Panel panel_ = Panel::None;  // what the row of `file_` shows instead of its name
    std::filesystem::path file_;
    std::array<char, 128> name_{};
    bool focus_ = false;
};

// "today", "yesterday", "5 days ago" or a date.
std::string dayLabel(std::filesystem::file_time_type changed);

}  // namespace sinter::ui
