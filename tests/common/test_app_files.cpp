#include "common/app_files.h"

#include <doctest/doctest.h>

namespace fs = std::filesystem;

TEST_CASE("the app's files: next to the program, else in the source tree")
{
    const fs::path dir = fs::temp_directory_path() / "sinter_test_app_files";
    fs::remove_all(dir);
    const fs::path program = dir / "program", source = dir / "source";
    fs::create_directories(program);

    // Neither: where an installation should have them.
    CHECK(sinter::findAppFiles(program, source).models == program / "models");
    CHECK(sinter::findAppFiles(program, source).fonts == program / "fonts");

    // A build that was not installed.
    fs::create_directories(source / "models");
    fs::create_directories(source / "assets" / "fonts");
    CHECK(sinter::findAppFiles(program, source).models == source / "models");
    CHECK(sinter::findAppFiles(program, source).fonts == source / "assets" / "fonts");

    // Installed: the source tree does not matter.
    fs::create_directories(program / "models");
    fs::create_directories(program / "fonts");
    CHECK(sinter::findAppFiles(program, source).models == program / "models");
    CHECK(sinter::findAppFiles(program, source).fonts == program / "fonts");
    fs::remove_all(dir);
}
