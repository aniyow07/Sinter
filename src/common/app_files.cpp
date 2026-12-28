#include "common/app_files.h"

#include <system_error>

namespace sinter {

namespace fs = std::filesystem;

namespace {

fs::path choose(const fs::path& installed, const fs::path& source)
{
    std::error_code ignored;
    return !fs::is_directory(installed, ignored) && fs::is_directory(source, ignored) ? source : installed;
}

}  // namespace

AppFiles findAppFiles(const fs::path& programDir, const fs::path& sourceDir)
{
    return {choose(programDir / "models", sourceDir / "models"), choose(programDir / "fonts", sourceDir / "assets" / "fonts")};
}

}  // namespace sinter
