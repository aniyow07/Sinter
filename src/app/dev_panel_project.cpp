// DevPanel, the projects part: keeps the open project's file in step with the mixer.

#include "app/dev_panel.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sinter {

namespace {

constexpr double kAutosaveSeconds = 1.0;  // without changes, then the project is saved
constexpr double kSectionSlack = 8.0;     // seconds a section's start may have moved since
const ImVec4 kErrorColor{1.0f, 0.4f, 0.4f, 1.0f};

bool playable(const library::SongEntry& song)  // the mixer can use it
{
    return song.state == library::SongEntry::State::Ready && !song.removing && song.beats &&
           song.beats->beats.size() >= 2 && !song.stems.empty();
}

int findSection(const library::SongEntry& song, const std::optional<project::SectionRef>& wanted)
{
    int best = -1;
    double bestDistance = kSectionSlack;
    if (!wanted) return best;
    for (int i = 0; i < static_cast<int>(song.sections.size()); ++i) {
        const auto& section = song.sections[static_cast<size_t>(i)];
        const double distance = std::abs(section.start - wanted->start);
        if (section.label == wanted->label && distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

}  // namespace

DevPanel::~DevPanel()
{
    saveProject();
}

const library::SongEntry* DevPanel::songByHash(const std::string& hash) const
{
    if (hash.empty()) return nullptr;
    for (const auto& song : library_.songs())
        if (song.hash == hash && playable(song)) return &song;
    return nullptr;
}

const library::SongEntry* DevPanel::songByTicket(std::int64_t ticket) const
{
    if (ticket == 0) return nullptr;
    for (const auto& song : library_.songs())
        if (song.ticket == ticket && playable(song)) return &song;
    return nullptr;
}

void DevPanel::updateProject()
{
    // Opening waits for the mixer to be silent, and for parts still being decoded.
    if (openRequested_) {
        bool busy = mixer_.playing() || mixLoading_.valid();
        for (const auto& slot : mixSlots_) busy = busy || slot.swapLoading.valid();
        if (!busy) {
            applyProject(*openRequested_);
            projectFile_ = openRequestedFile_;
            project_ = *openRequested_;
            openRequested_.reset();
        }
    }

    // Songs the project names: put in place once the library has them (again).
    if (mixMaster_ == 0)
        if (const auto* song = songByHash(masterWanted_.hash)) mixMaster_ = song->ticket;
    if (const auto* song = songByTicket(mixMaster_)) masterWanted_ = {song->hash, song->title};
    for (auto& slot : mixSlots_) {
        if (!slot.used) continue;
        if (slot.ticket == 0) {
            if (const auto* song = songByHash(slot.wanted.song.hash)) {
                const auto stem = std::find_if(song->stems.begin(), song->stems.end(),
                                               [&](const auto& s) { return s.type == slot.wanted.stem; });
                if (stem == song->stems.end()) continue;  // guitar or piano of a song no longer split in 6
                slot.ticket = song->ticket;
                slot.stem = static_cast<int>(stem - song->stems.begin());
                slot.section = findSection(*song, slot.wanted.section);
            }
        }
        if (const auto* song = songByTicket(slot.ticket)) {
            slot.stem = std::clamp(slot.stem, 0, static_cast<int>(song->stems.size()) - 1);
            slot.wanted.song = {song->hash, song->title};
            slot.wanted.stem = song->stems[static_cast<size_t>(slot.stem)].type;
            slot.wanted.section.reset();
            if (slot.section >= 0 && slot.section < static_cast<int>(song->sections.size())) {
                const auto& section = song->sections[static_cast<size_t>(slot.section)];
                slot.wanted.section = project::SectionRef{section.label, section.start};
            }
        }
    }

    // Autosave.
    if (projectFile_.empty() || openRequested_) return;
    const project::Project now = captureProject();
    if (now != lastSeen_) {
        lastSeen_ = now;
        changedAt_ = ImGui::GetTime();
    }
    if (now != project_ && ImGui::GetTime() - changedAt_ >= kAutosaveSeconds) {
        if (!saveProject()) changedAt_ = ImGui::GetTime() + 4.0;  // try again in a while
    }
}

project::Project DevPanel::captureProject() const
{
    project::Project p;
    p.name = project_.name;
    p.master = masterWanted_;
    p.clicks = mixClicks_;
    p.matched = mixMatched_;
    p.phraseBars = mixPhraseBars_;
    for (const auto& slot : mixSlots_) {
        if (!slot.used) continue;
        project::Slot saved = slot.wanted;
        saved.role = library::roleKey(slot.role);
        saved.gain = slot.gain;
        saved.mute = slot.mute;
        p.slots.push_back(std::move(saved));
    }
    return p;
}

void DevPanel::applyProject(const project::Project& p)
{
    for (int s = 0; s < Mixer::kSlots; ++s) removeSlot(s);
    mixMaster_ = 0;
    masterWanted_ = p.master;
    mixError_.clear();
    mixClicks_ = p.clicks;
    mixMatched_ = p.matched;
    mixPhraseBars_ = p.phraseBars;
    mixer_.setClicks(mixClicks_);
    mixer_.setMatched(mixMatched_);
    mixer_.setPhraseBars(mixPhraseBars_);
    for (int s = 0; s < Mixer::kSlots && s < static_cast<int>(p.slots.size()); ++s) {
        const auto& saved = p.slots[static_cast<size_t>(s)];
        addSlot(library::roleFromKey(saved.role).value_or(library::Role::Texture));  // the first free one: s
        auto& slot = mixSlots_[static_cast<size_t>(s)];
        slot.wanted = saved;
        slot.gain = saved.gain;
        slot.mute = saved.mute;
        mixer_.setGain(s, slot.gain);
        mixer_.setMute(s, slot.mute);
    }
}

bool DevPanel::saveProject()
{
    if (projectFile_.empty() || openRequested_) return true;  // nothing open, or its mix is not in place yet
    project::Project now = captureProject();
    if (now == project_) return true;
    if (!projects_.save(projectFile_, now, projectError_)) return false;
    project_ = std::move(now);
    projectError_.clear();
    return true;
}

void DevPanel::openProject(const std::filesystem::path& file)
{
    if (openRequested_ || file == projectFile_ || !saveProject()) return;  // unsaved work is never dropped
    auto loaded = projects_.load(file, projectError_);
    if (!loaded) return;
    projectError_.clear();
    mixer_.stop();
    openRequested_ = std::move(loaded);
    openRequestedFile_ = file;
}

void DevPanel::newProject(bool keepMix)
{
    if (openRequested_ || !saveProject()) return;
    project::Project p;
    if (keepMix) p = captureProject();
    else
        for (const library::Role role : library::kRoles) p.slots.push_back({.role = std::string(library::roleKey(role))});
    p.name = "Untitled";
    const auto file = projects_.create(p, projectError_);
    if (!file) return;
    projectError_.clear();
    if (keepMix) {  // the mix plays on
        projectFile_ = *file;
        project_ = std::move(p);
    } else {
        openProject(*file);
    }
}

void DevPanel::drawProject()
{
    ImGui::TextDisabled("Project");
    const bool open = !projectFile_.empty();
    ImGui::SetNextItemWidth(260.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::BeginCombo("##project", open ? project_.name.c_str() : "open a project...")) {
        if (ImGui::IsWindowAppearing()) projectList_ = projects_.list();
        if (projectList_.empty()) ImGui::TextDisabled("No projects yet");
        for (size_t i = 0; i < projectList_.size(); ++i) {
            const auto& entry = projectList_[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(!entry.error.empty());
            const std::string label = entry.name + (entry.error.empty() ? "  (" + std::to_string(entry.parts) + " parts)" : "  (cannot open)");
            if (ImGui::Selectable(label.c_str(), entry.file == projectFile_)) openProject(entry.file);
            ImGui::EndDisabled();
            if (!entry.error.empty()) ImGui::SetItemTooltip("%s", entry.error.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New")) newProject(false);
    ImGui::SetItemTooltip("An empty project. The open one is saved first; what plays stops.");
    ImGui::SameLine();
    if (ImGui::Button(open ? "Save a copy" : "Save this mix")) newProject(true);
    ImGui::SameLine();
    ImGui::BeginDisabled(!open || openRequested_.has_value());
    if (ImGui::Button("Rename")) {
        std::snprintf(projectName_.data(), projectName_.size(), "%s", project_.name.c_str());
        ImGui::OpenPopup("rename project");
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete project")) ImGui::OpenPopup("Delete project?");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (openRequested_) ImGui::TextDisabled("opening...");
    else if (open) ImGui::TextDisabled(captureProject() == project_ ? "saved" : "saving...");
    else ImGui::TextDisabled("not a project yet: changes are not saved");
    if (!projectError_.empty()) ImGui::TextColored(kErrorColor, "%s", projectError_.c_str());

    if (ImGui::BeginPopup("rename project")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("name", projectName_.data(), projectName_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("OK") || enter) && projectName_[0] != '\0') {
            if (saveProject())
                if (const auto file = projects_.rename(projectFile_, projectName_.data(), projectError_)) {
                    projectFile_ = *file;
                    project_.name = projectName_.data();
                    projectError_.clear();
                }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Delete project?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Move \"%s\" to the recycle bin?", project_.name.c_str());
        ImGui::TextUnformatted("Your songs stay. The mix stays open, but is no longer saved.");
        if (ImGui::Button("Delete")) {
            if (projects_.remove(projectFile_, projectError_)) {
                projectFile_.clear();
                project_ = {};
                projectError_.clear();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::SetItemDefaultFocus();
        ImGui::EndPopup();
    }
}

}  // namespace sinter
