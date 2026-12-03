#pragma once

// ProjectStore: the folder holding one file per project. UI thread only.

#include "project/project.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sinter::project {

// For finding a project by name: capital letters and spaces at the ends do not count.
std::string trimmed(std::string_view name);
bool sameName(std::string_view a, std::string_view b);
bool nameContains(std::string_view name, std::string_view search);  // an empty search is in every name

class ProjectStore {
public:
    struct Entry {
        std::filesystem::path file;
        std::string name;
        std::filesystem::file_time_type changed{};
        int parts = 0;      // slots with a song
        std::string error;  // why it cannot be opened (empty: it can)
    };
    // Puts a file away; false if it could not.
    using TrashFunction = std::function<bool(const std::filesystem::path&)>;

    // Documents\Sinter.
    static std::filesystem::path defaultFolder();
    static bool moveToRecycleBin(const std::filesystem::path& file);

    explicit ProjectStore(std::filesystem::path folder, TrashFunction trash = moveToRecycleBin);

    // Every project file, the last changed first; damaged ones too, with their error.
    std::vector<Entry> list() const;

    // All return false / nullopt and set `error` on failure, with the files left as they were.
    std::optional<std::filesystem::path> create(const Project& project, std::string& error);
    std::optional<Project> load(const std::filesystem::path& file, std::string& error) const;
    bool save(const std::filesystem::path& file, const Project& project, std::string& error);
    // Gives the project another name, and its file too. Returns the file's new path.
    std::optional<std::filesystem::path> rename(const std::filesystem::path& file, const std::string& name,
                                                std::string& error);
    bool remove(const std::filesystem::path& file, std::string& error);

private:
    std::filesystem::path freeFile(const std::string& name, const std::filesystem::path& own = {}) const;

    std::filesystem::path folder_;
    TrashFunction trash_;
};

}  // namespace sinter::project
