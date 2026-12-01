#include "ui/library_map.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "library/fit_part.h"
#include "ui/map_layout.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace sinter::ui {

namespace {

bool onMap(const library::SongEntry& song)
{
    return song.state == library::SongEntry::State::Ready && song.beats && song.beats->beats.size() >= 2 && song.key &&
           !song.stems.empty();
}

const library::SongEntry* findSong(const library::Library& library, std::int64_t ticket)
{
    for (const auto& song : library.songs())
        if (song.ticket == ticket && onMap(song)) return &song;
    return nullptr;
}

// All stems together over the whole song, in dB.
double songEnergy(const library::SongEntry& song)
{
    double power = 0.0;
    for (const auto& stem : song.stems) {
        if (!stem.features) continue;
        const auto s = analysis::summarize(*stem.features, 0.0, song.durationSeconds, stem.gain);
        if (!s.silent()) power += std::pow(10.0, s.energyDb / 10.0);
    }
    return power > 0.0 ? 10.0 * std::log10(power) : analysis::FeatureSummary::kSilentEnergyDb;
}

std::string partName(const library::SongEntry& song, int stem, int section)
{
    std::string name = stem >= 0 && stem < static_cast<int>(song.stems.size()) ? song.stems[static_cast<size_t>(stem)].type : "?";
    if (section >= 0 && section < static_cast<int>(song.sections.size())) {
        const auto& s = song.sections[static_cast<size_t>(section)];
        name += " from the " + s.label + " (bars " + std::to_string(s.startBar + 1) + "-" + std::to_string(s.endBar) + ")";
    } else {
        name += ", whole song";
    }
    return name;
}

}  // namespace

std::string LibraryMap::signature(const library::Library& library) const
{
    std::string sig = std::to_string(grabbed_) + "/" + std::to_string(grabbedStem_) + "/" + std::to_string(grabbedSection_);
    for (const auto& song : library.songs()) {
        if (!onMap(song)) continue;
        int measured = 0;
        for (const auto& stem : song.stems) measured += stem.features ? 1 : 0;
        sig += ";" + std::to_string(song.ticket) + "," + std::to_string(song.beats->beats.size()) + "," +
               std::to_string(song.key->key) + "," + std::to_string(song.sections.size()) + "," + std::to_string(measured) +
               "," + std::to_string(song.overrides.beatOneShift) + "," + std::to_string(song.overrides.tempoScale);
        for (const auto& s : song.sections) sig += "," + std::to_string(s.startBar);
    }
    return sig;
}

void LibraryMap::rebuild(const library::Library& library)
{
    dots_.clear();
    const library::SongEntry* grabbed = findSong(library, grabbed_);
    std::optional<analysis::FitPart> grabbedPart;
    analysis::FitMaster master;
    if (grabbed) {
        grabbedPart = library::fitPart(*grabbed, grabbedStem_, grabbedSection_);
        master = library::fitMaster(*grabbed);
    }
    for (const auto& song : library.songs()) {
        if (!onMap(song)) continue;
        SongDot dot;
        dot.energyDb = songEnergy(song);
        if (grabbedPart && song.ticket != grabbed_) {
            const std::span<const analysis::FitPart> mix(&*grabbedPart, 1);
            for (int stem = 0; stem < static_cast<int>(song.stems.size()); ++stem) {
                const auto parts = library::fitParts(song, stem);  // whole song, then each section
                for (size_t i = 0; i < parts.size(); ++i) {
                    const auto score = analysis::fitScore(parts[i], master, mix);
                    if (score.total > dot.bestFit) {
                        dot.bestFit = score.total;
                        dot.bestStem = stem;
                        dot.bestSection = static_cast<int>(i) - 1;
                        dot.bestScore = score;
                    }
                }
            }
        }
        dots_[song.ticket] = dot;
    }
}

void LibraryMap::draw(const library::Library& library)
{
    ImGui::SetNextWindowSize(ImVec2(720.0f, 620.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Map")) {
        ImGui::End();
        return;
    }
    if (!findSong(library, grabbed_)) grabbed_ = 0;
    if (const auto sig = signature(library); sig != builtFor_) {
        rebuild(library);
        builtFor_ = sig;
    }

    drawGrabbed(library);

    // Plot area: rows of keys down the left, tempo along the bottom.
    const float scale = ImGui::GetStyle().FontScaleDpi;
    const float labelWidth = 70.0f * scale, axisHeight = ImGui::GetTextLineHeightWithSpacing() * 1.5f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 size(std::max(avail.x, 200.0f), std::max(avail.y, 200.0f));
    const ImVec2 plotMin(origin.x + labelWidth, origin.y);
    const ImVec2 plotMax(origin.x + size.x - 10.0f * scale, origin.y + size.y - axisHeight);
    const float rowHeight = (plotMax.y - plotMin.y) / kMapRows;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Separator, 0.5f);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_TextDisabled);

    for (int row = 0; row < kMapRows; ++row) {
        const float y = plotMin.y + (static_cast<float>(row) + 0.5f) * rowHeight;
        draw->AddLine(ImVec2(plotMin.x, y), ImVec2(plotMax.x, y), grid);
        draw->AddText(ImVec2(origin.x, y - ImGui::GetTextLineHeight() * 0.5f), text, rowLabel(row).c_str());
    }
    for (const double bpm : {80.0, 90.0, 100.0, 110.0, 120.0, 130.0, 140.0, 150.0}) {
        const float x = plotMin.x + static_cast<float>(tempoX(bpm)) * (plotMax.x - plotMin.x);
        draw->AddLine(ImVec2(x, plotMin.y), ImVec2(x, plotMax.y), grid);
        const std::string label = bpm == 80.0 ? "80 / 160" : std::to_string(static_cast<int>(bpm));
        draw->AddText(ImVec2(x + 2.0f, plotMax.y + 2.0f), text, label.c_str());
    }
    draw->AddText(ImVec2(plotMax.x - 220.0f * scale, plotMax.y + ImGui::GetTextLineHeight() + 2.0f), text,
                  "BPM (half and double time fold together)");

    double low = 1e9, high = -1e9;
    for (const auto& [ticket, dot] : dots_)
        if (dot.energyDb > analysis::FeatureSummary::kSilentEnergyDb) {
            low = std::min(low, dot.energyDb);
            high = std::max(high, dot.energyDb);
        }

    // Dots. Songs on the same key and tempo are spread a little up and down so all stay visible.
    const float radius = 6.0f * scale;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const library::SongEntry* hovered = nullptr;
    float hoveredDistance = radius * 1.6f;
    for (const auto& song : library.songs()) {
        const auto it = dots_.find(song.ticket);
        if (it == dots_.end() || !onMap(song)) continue;
        const SongDot& dot = it->second;
        const double bpm = analysis::medianBpm(song.beats->beats);
        const float jitter = static_cast<float>(std::hash<std::int64_t>{}(song.ticket) % 1000) / 1000.0f - 0.5f;
        const ImVec2 at(plotMin.x + static_cast<float>(tempoX(bpm)) * (plotMax.x - plotMin.x),
                        plotMin.y + (static_cast<float>(fifthsRow(song.key->key)) + 0.5f + 0.6f * jitter) * rowHeight);
        const auto rgb = energyColor(energyShade(dot.energyDb, low, high));
        // Grabbed: every song shows its fit (bright and big = fits well); the grabbed one is ringed.
        float alpha = 1.0f, r = radius;
        if (grabbed_ != 0 && song.ticket != grabbed_) {
            const auto fit = static_cast<float>(std::clamp(dot.bestFit, 0.0, 1.0));
            alpha = 0.15f + 0.85f * fit * fit;
            r = radius * (0.6f + 0.8f * fit);
        }
        const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], alpha));
        if (song.key->confidence < analysis::kKeyConfidenceFloor) draw->AddCircle(at, r, color, 0, 2.0f);  // unsure key
        else draw->AddCircleFilled(at, r, color);
        if (song.ticket == grabbed_) draw->AddCircle(at, r + 4.0f * scale, ImGui::GetColorU32(ImGuiCol_Text), 0, 2.0f);
        const float d = std::hypot(mouse.x - at.x, mouse.y - at.y);
        if (d < hoveredDistance) {
            hoveredDistance = d;
            hovered = &song;
        }
    }

    ImGui::InvisibleButton("map", size);
    if (hovered && ImGui::IsItemHovered()) {
        const SongDot& dot = dots_[hovered->ticket];
        const double bpm = analysis::medianBpm(hovered->beats->beats);
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(hovered->title.c_str());
        ImGui::Text("%.1f BPM, %s%s, %.1f dB", bpm, analysis::keyName(hovered->key->key).c_str(),
                    hovered->key->confidence < analysis::kKeyConfidenceFloor ? " (unsure)" : "", dot.energyDb);
        if (grabbed_ != 0 && hovered->ticket != grabbed_ && dot.bestStem >= 0) {
            const auto& f = dot.bestScore;
            ImGui::Separator();
            ImGui::Text("Best fit %.2f: %s", dot.bestFit, partName(*hovered, dot.bestStem, dot.bestSection).c_str());
            ImGui::TextDisabled("tempo %.2f  key %.2f  energy %.2f  clash %.2f  (x%.2f stretch, %+d semitones)", f.tempo,
                                f.key, f.energy, f.clash, f.stretch, f.keyShift);
        }
        ImGui::TextDisabled("Click to grab one of its stems.");
        ImGui::EndTooltip();
    }
    if (hovered && ImGui::IsItemClicked()) {
        if (hovered->ticket != grabbed_) {
            grabbed_ = hovered->ticket;
            grabbedStem_ = 0;
            grabbedSection_ = -1;
        }
    }
    ImGui::End();
}

void LibraryMap::drawGrabbed(const library::Library& library)
{
    const library::SongEntry* song = findSong(library, grabbed_);
    if (!song) {
        ImGui::TextDisabled("Click a song to grab one of its stems: the songs that fit it light up.");
        return;
    }
    ImGui::Text("Grabbed: %s", song->title.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("let go")) {
        grabbed_ = 0;
        return;
    }
    grabbedStem_ = std::clamp(grabbedStem_, 0, static_cast<int>(song->stems.size()) - 1);
    for (int i = 0; i < static_cast<int>(song->stems.size()); ++i) {
        if (i > 0) ImGui::SameLine();
        ImGui::RadioButton(song->stems[static_cast<size_t>(i)].type.c_str(), &grabbedStem_, i);
    }
    ImGui::SameLine();
    if (grabbedSection_ >= static_cast<int>(song->sections.size())) grabbedSection_ = -1;
    const std::string current =
        grabbedSection_ < 0 ? std::string("whole song") : song->sections[static_cast<size_t>(grabbedSection_)].label +
                                                               " (bars " +
                                                               std::to_string(song->sections[static_cast<size_t>(grabbedSection_)].startBar + 1) + ")";
    ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::BeginCombo("##grabbed section", current.c_str())) {
        if (ImGui::Selectable("whole song", grabbedSection_ < 0)) grabbedSection_ = -1;
        for (int i = 0; i < static_cast<int>(song->sections.size()); ++i) {
            const auto& s = song->sections[static_cast<size_t>(i)];
            const std::string label = s.label + " (bars " + std::to_string(s.startBar + 1) + "-" + std::to_string(s.endBar) + ")";
            ImGui::PushID(i);
            if (ImGui::Selectable(label.c_str(), grabbedSection_ == i)) grabbedSection_ = i;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
}

}  // namespace sinter::ui
