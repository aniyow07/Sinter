#include "ui/fonts.h"

#include "imgui.h"

#include <map>
#include <string>

namespace sinter::ui {

namespace {

constexpr std::array<FontSet, 4> kSets = {{
    {"pixel", "Retro pixel", {{{"Silkscreen-Regular.ttf", 0.95f}, {"VT323-Regular.ttf", 1.2f}, {"VT323-Regular.ttf", 1.2f}, {"VT323-Regular.ttf", 1.2f}}}},
    {"saira", "Saira and brush", {{{"Michroma-Regular.ttf", 0.95f}, {"SairaSemiCondensed-SemiBold.ttf", 1.4f}, {"VT323-Regular.ttf", 1.2f}, {"CaveatBrush-Regular.ttf", 1.2f}}}},
    {"marker", "Barlow and marker", {{{"BarlowSemiCondensed-SemiBold.ttf", 1.25f}, {"BarlowSemiCondensed-SemiBold.ttf", 1.15f}, {"ShareTechMono-Regular.ttf", 1.05f}, {"PermanentMarker-Regular.ttf", 1.1f}}}},
    {"plain", "Plain, easy to read", {{{"AtkinsonHyperlegible-Regular.ttf", 1.2f}, {"AtkinsonHyperlegible-Bold.ttf", 1.0f}, {"AtkinsonHyperlegible-Regular.ttf", 1.1f}, {"AtkinsonHyperlegible-Regular.ttf", 1.1f}}}},
}};

}  // namespace

std::span<const FontSet> fontSets()
{
    return kSets;
}

const FontSet& fontSetById(std::string_view id)
{
    for (const auto& s : kSets)
        if (s.id == id) return s;
    return kSets.front();
}

Fonts::Fonts(const std::filesystem::path& folder)
{
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    ImFont* standard = atlas->AddFontDefault();  // first: what the old panel uses
    std::map<std::string_view, ImFont*> loaded;
    for (size_t s = 0; s < kSets.size(); ++s)
        for (size_t k = 0; k < kSets[s].faces.size(); ++k) {
            const auto name = kSets[s].faces[k].file;
            auto it = loaded.find(name);
            if (it == loaded.end()) {
                ImFont* font = nullptr;
                const auto path = (folder / name).u8string();
                std::error_code ec;
                if (std::filesystem::exists(folder / name, ec))
                    font = atlas->AddFontFromFileTTF(reinterpret_cast<const char*>(path.c_str()));
                it = loaded.emplace(name, font != nullptr ? font : standard).first;
            }
            fonts_[s][k] = it->second;
        }
}

ImFont* Fonts::font(const FontSet& set, TextKind kind) const
{
    for (size_t s = 0; s < kSets.size(); ++s)
        if (kSets[s].id == set.id) return fonts_[s][static_cast<size_t>(kind)];
    return fonts_[0][static_cast<size_t>(kind)];
}

}  // namespace sinter::ui
