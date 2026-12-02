#pragma once

// The four font sets the user can choose from. The files are in assets/fonts; a missing one is
// replaced by ImGui's own font.

#include <array>
#include <filesystem>
#include <span>
#include <string_view>

struct ImFont;

namespace sinter::ui {

// What a piece of text is: each set has a font for each.
enum class TextKind { Logo, Plain, Lcd, Name };  // Name: song and project names on their labels

struct FontSet {
    struct Face {
        std::string_view file;
        float scale;  // sizes differ between fonts: this evens them out
    };
    std::string_view id;    // saved in the settings: never change one
    std::string_view name;  // for the user
    std::array<Face, 4> faces;  // by TextKind
};

std::span<const FontSet> fontSets();
const FontSet& fontSetById(std::string_view id);  // the first one if there is none with that id

// Loads every set into ImGui (once, after the context exists). UI thread only.
class Fonts {
public:
    explicit Fonts(const std::filesystem::path& folder);
    ImFont* font(const FontSet& set, TextKind kind) const;

private:
    std::array<std::array<ImFont*, 4>, 4> fonts_{};  // [set][kind]
};

}  // namespace sinter::ui
