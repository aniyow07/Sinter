#pragma once

// ProjectSession: the open project. Keeps its file in step with the mix (autosave); opening
// another one saves this one first, and waits until the mix is silent.

#include "project/project_store.h"
#include "session/mix_session.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sinter::session {

class ProjectSession {
public:
    ProjectSession(project::ProjectStore store, MixSession& mix);
    ~ProjectSession();  // saves
    ProjectSession(const ProjectSession&) = delete;
    ProjectSession& operator=(const ProjectSession&) = delete;

    void update(double now);  // once per frame, before MixSession::update(); `now`: seconds

    bool isOpen() const { return !file_.empty(); }
    bool opening() const { return request_.has_value(); }
    bool saved() const { return current() == project_; }
    const std::string& name() const { return project_.name; }
    const std::filesystem::path& file() const { return file_; }
    const std::string& error() const { return error_; }
    std::vector<project::ProjectStore::Entry> list() const { return store_.list(); }

    void open(const std::filesystem::path& file);  // stops the mix
    void createEmpty(const std::string& name = "Untitled");  // a new project, opened
    void createFromMix();                          // the mix plays on, now as a new project
    // The open project or any other. Deleting puts it in the recycle bin; if it was open, its mix
    // stays, unsaved.
    void rename(const std::filesystem::path& file, const std::string& name);
    void rename(const std::string& name) { rename(file_, name); }
    void remove(const std::filesystem::path& file);
    void remove() { remove(file_); }
    bool save();                                   // if something changed; false + error()

private:
    project::Project current() const;  // the mix as it is now, with the project's name

    project::ProjectStore store_;
    MixSession& mix_;
    std::filesystem::path file_;  // empty: none open
    project::Project project_;    // as last saved
    project::Project seen_;       // the mix in the last frame, changed at changedAt_
    double changedAt_ = 0.0;
    std::optional<project::Project> request_;  // put in place once the mix is idle
    std::filesystem::path requestFile_;
    std::string error_;
};

}  // namespace sinter::session
