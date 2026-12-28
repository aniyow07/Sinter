// sinter_convert_demucs: the original Demucs files -> the ONNX networks the app runs.
//
//   sinter_convert_demucs --from <originals folder> --to <models folder> <recipe>...
//
// Run by the setup wizard. Networks that are already there and right are left alone, so it can be
// run again after a failure. Exit code: 0 all there, 1 something failed (said on stderr), 2 usage.

#include "convert/recipe.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <string_view>
#include <vector>

using namespace sinter;
namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv)
{
    fs::path from, to;
    std::vector<fs::path> recipes;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        if (arg == L"--from" && i + 1 < argc) from = argv[++i];
        else if (arg == L"--to" && i + 1 < argc) to = argv[++i];
        else recipes.emplace_back(arg);
    }
    if (from.empty() || to.empty() || recipes.empty()) {
        std::fprintf(stderr, "usage: sinter_convert_demucs --from <originals folder> --to <models folder> <recipe>...\n");
        return 2;
    }

    try {
        for (const fs::path& file : recipes) {
            const convert::Recipe recipe = convert::loadRecipe(file);
            for (const convert::Network& network : recipe.networks) {
                const auto outcome = convert::convertNetwork(recipe, network, from, to);
                std::printf("%s: %s\n", network.output.c_str(),
                            outcome == convert::Outcome::converted ? "converted" : "already there");
                std::fflush(stdout);
            }
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "error: %s\n", error.what());
        return 1;
    }
    return 0;
}
