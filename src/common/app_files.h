#pragma once

#include <filesystem>

namespace sinter {

// Where the app's own files are (not the user's songs or projects).
struct AppFiles {
    std::filesystem::path models;
    std::filesystem::path fonts;
};

// Installed, they are in `models` and `fonts` next to the program. A folder that is not there is
// taken from the source tree (`sourceDir`), so a build runs without being installed. If neither
// is there, the answer is the folder next to the program: where an installation should have it.
AppFiles findAppFiles(const std::filesystem::path& programDir, const std::filesystem::path& sourceDir);

}  // namespace sinter
