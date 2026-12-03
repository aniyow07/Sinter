#include "session/project_session.h"

#include <utility>

namespace sinter::session {

namespace {
constexpr double kAutosaveSeconds = 1.0;  // without changes, then the project is saved
constexpr double kRetrySeconds = 4.0;     // after a save that failed
}  // namespace

ProjectSession::ProjectSession(project::ProjectStore store, MixSession& mix) : store_(std::move(store)), mix_(mix) {}

ProjectSession::~ProjectSession()
{
    save();
}

project::Project ProjectSession::current() const
{
    project::Project p = mix_.capture();
    p.name = project_.name;
    return p;
}

void ProjectSession::update(double now)
{
    if (request_ && mix_.idle()) {
        mix_.apply(*request_);
        file_ = requestFile_;
        project_ = std::move(*request_);
        request_.reset();
    }
    if (!isOpen() || request_) return;
    project::Project p = current();
    if (p != seen_) {
        seen_ = std::move(p);
        changedAt_ = now;
    }
    if (seen_ != project_ && now - changedAt_ >= kAutosaveSeconds && !save()) changedAt_ = now + kRetrySeconds;
}

bool ProjectSession::save()
{
    if (!isOpen() || request_) return true;  // nothing open, or its mix is not in place yet
    project::Project p = current();
    if (p == project_) return true;
    if (!store_.save(file_, p, error_)) return false;
    project_ = std::move(p);
    error_.clear();
    return true;
}

void ProjectSession::open(const std::filesystem::path& file)
{
    error_.clear();
    if (request_ || file == file_ || !save()) return;  // unsaved work is never dropped
    auto loaded = store_.load(file, error_);
    if (!loaded) return;
    error_.clear();
    mix_.stop();
    request_ = std::move(loaded);
    requestFile_ = file;
}

void ProjectSession::createEmpty(const std::string& name)
{
    error_.clear();
    if (request_ || !save()) return;
    project::Project p;
    p.name = name;
    for (const library::Role role : library::kRoles) {
        project::Slot slot;
        slot.role = library::roleKey(role);
        p.slots.push_back(std::move(slot));
    }
    if (const auto file = store_.create(p, error_)) open(*file);
}

void ProjectSession::createFromMix()
{
    error_.clear();
    if (request_ || !save()) return;
    project::Project p = mix_.capture();
    p.name = "Untitled";
    const auto file = store_.create(p, error_);
    if (!file) return;
    error_.clear();
    file_ = *file;
    project_ = std::move(p);
}

void ProjectSession::rename(const std::filesystem::path& file, const std::string& name)
{
    const bool current = file == file_;
    if (file.empty() || request_ || name.empty() || (current && !save())) return;
    const auto renamed = store_.rename(file, name, error_);
    if (!renamed) return;
    error_.clear();
    if (!current) return;
    file_ = *renamed;
    project_.name = name;
}

void ProjectSession::remove(const std::filesystem::path& file)
{
    const bool current = file == file_;
    if (file.empty() || request_ || !store_.remove(file, error_)) return;
    error_.clear();
    if (!current) return;
    file_.clear();
    project_ = {};
}

}  // namespace sinter::session
