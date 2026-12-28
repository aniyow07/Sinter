#pragma once

// Which model files adding a song needs, by the names the setup wizard uses for them.

#include <filesystem>
#include <string>
#include <vector>

namespace sinter::library {

// What cannot be done because its files are not all in `modelsDir`: "Vocals", "Instruments",
// "Beats", "Key". Empty when songs can be added. Sections are optional: see hasSectionModels().
std::vector<std::string> missingModels(const std::filesystem::path& modelsDir);

// Whether the section models are there. Without them songs are added without sections.
bool hasSectionModels(const std::filesystem::path& modelsDir);

}  // namespace sinter::library
