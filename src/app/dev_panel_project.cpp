// DevPanel, the projects row.

#include "app/dev_panel.h"

#include "imgui.h"

#include <cstdio>

namespace sinter {

namespace {
const ImVec4 kErrorColor{1.0f, 0.4f, 0.4f, 1.0f};
}

void DevPanel::drawProject()
{
    ImGui::TextDisabled("Project");
    const bool open = projects_.isOpen();
    ImGui::SetNextItemWidth(260.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::BeginCombo("##project", open ? projects_.name().c_str() : "open a project...")) {
        if (ImGui::IsWindowAppearing()) projectList_ = projects_.list();
        if (projectList_.empty()) ImGui::TextDisabled("No projects yet");
        for (size_t i = 0; i < projectList_.size(); ++i) {
            const auto& entry = projectList_[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(!entry.error.empty());
            const std::string label = entry.name + (entry.error.empty() ? "  (" + std::to_string(entry.parts) + " parts)" : "  (cannot open)");
            if (ImGui::Selectable(label.c_str(), entry.file == projects_.file())) projects_.open(entry.file);
            ImGui::EndDisabled();
            if (!entry.error.empty()) ImGui::SetItemTooltip("%s", entry.error.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New")) projects_.createEmpty();
    ImGui::SetItemTooltip("An empty project. The open one is saved first; what plays stops.");
    ImGui::SameLine();
    if (ImGui::Button(open ? "Save a copy" : "Save this mix")) projects_.createFromMix();
    ImGui::SameLine();
    ImGui::BeginDisabled(!open || projects_.opening());
    if (ImGui::Button("Rename")) {
        std::snprintf(projectName_.data(), projectName_.size(), "%s", projects_.name().c_str());
        ImGui::OpenPopup("rename project");
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete project")) ImGui::OpenPopup("Delete project?");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (projects_.opening()) ImGui::TextDisabled("opening...");
    else if (open) ImGui::TextDisabled(projects_.saved() ? "saved" : "saving...");
    else ImGui::TextDisabled("not a project yet: changes are not saved");
    if (!projects_.error().empty()) ImGui::TextColored(kErrorColor, "%s", projects_.error().c_str());

    if (ImGui::BeginPopup("rename project")) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("name", projectName_.data(), projectName_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("OK") || enter) && projectName_[0] != '\0') {
            projects_.rename(projectName_.data());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Delete project?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Move \"%s\" to the recycle bin?", projects_.name().c_str());
        ImGui::TextUnformatted("Your songs stay. The mix stays open, but is no longer saved.");
        if (ImGui::Button("Delete")) {
            projects_.remove();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::SetItemDefaultFocus();
        ImGui::EndPopup();
    }
}

}  // namespace sinter
