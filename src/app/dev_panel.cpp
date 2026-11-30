#include "app/dev_panel.h"

#include "audio/audio_output.h"
#include "audio/player.h"
#include "audio/tone_generator.h"
#include "common/realtime_guard.h"

#include <SDL3/SDL.h>

#include "imgui.h"

#include <cmath>
#include <utility>

namespace sinter {

namespace {

std::string formatTime(double seconds)
{
    const int total = static_cast<int>(std::floor(std::max(0.0, seconds)));
    char text[32];
    std::snprintf(text, sizeof(text), "%d:%02d", total / 60, total % 60);
    return text;
}

const ImVec4 kErrorColor{1.0f, 0.4f, 0.4f, 1.0f};

} // namespace

DevPanel::DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player,
                   std::string audioError)
    : window_(window), audio_(audio), tone_(tone), player_(player), audioError_(std::move(audioError))
{
    tone_.setVolume(toneVolume_);
}

void DevPanel::draw()
{
    {
        std::lock_guard lock(chosenMutex_);
        if (!chosenFile_.empty()) {
            player_.load(chosenFile_);
            chosenFile_.clear();
        }
    }

    ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    if (!audioError_.empty()) {
        ImGui::TextColored(kErrorColor, "Audio device error: %s", audioError_.c_str());
    } else {
        drawPlayer();
        ImGui::Separator();
        drawTone();
        ImGui::Separator();
        drawDevice();
    }
    ImGui::Separator();
    ImGui::Text("UI: %.1f FPS", ImGui::GetIO().Framerate);
    ImGui::End();
}

void DevPanel::drawPlayer()
{
    const Player::Status s = player_.status();

    ImGui::TextDisabled("Song");
    ImGui::BeginDisabled(player_.isLoading());
    if (ImGui::Button("Open song...")) openFileDialog();
    ImGui::EndDisabled();
    ImGui::SameLine();
    switch (s.state) {
    case Player::State::Empty:   ImGui::TextUnformatted("No song loaded"); break;
    case Player::State::Loading: ImGui::Text("Loading %s ...", s.fileName.c_str()); break;
    case Player::State::Ready:   ImGui::TextUnformatted(s.fileName.c_str()); break;
    case Player::State::Failed:  ImGui::TextColored(kErrorColor, "Could not load"); break;
    }
    if (!s.error.empty()) ImGui::TextColored(kErrorColor, "%s", s.error.c_str());

    const bool hasSong = s.durationSeconds > 0.0;
    ImGui::BeginDisabled(!hasSong);
    if (ImGui::Button(s.playing ? "Pause" : "Play")) s.playing ? player_.pause() : player_.play();
    ImGui::SameLine();
    if (ImGui::Button("Stop")) player_.stop();
    ImGui::SameLine();

    // Position bar: drag to scrub, the jump happens on release (one fade, not one per frame).
    const bool dragging = seekDrag_ >= 0.0f;
    float shown = dragging ? seekDrag_ : static_cast<float>(s.positionSeconds);
    const std::string label = formatTime(shown) + " / " + formatTime(s.durationSeconds);
    ImGui::SetNextItemWidth(320.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::SliderFloat("##position", &shown, 0.0f, static_cast<float>(std::max(s.durationSeconds, 0.001)),
                           label.c_str(), ImGuiSliderFlags_NoInput))
        seekDrag_ = shown;
    if (ImGui::IsItemActivated()) seekDrag_ = shown;
    if (ImGui::IsItemDeactivated()) {
        if (seekDrag_ >= 0.0f) player_.seek(seekDrag_);
        seekDrag_ = -1.0f;
    }
    ImGui::EndDisabled();
}

void DevPanel::drawTone()
{
    ImGui::TextDisabled("Test tone");
    if (ImGui::Button(toneOn_ ? "Stop tone" : "Play tone (440 Hz)")) {
        toneOn_ = !toneOn_;
        tone_.setOn(toneOn_);
    }
    if (ImGui::SliderFloat("Volume", &toneVolume_, 0.0f, 1.0f)) tone_.setVolume(toneVolume_);
}

void DevPanel::drawDevice()
{
    const auto info = audio_.deviceInfo();
    ImGui::TextDisabled("Device");
    ImGui::Text("Device: %s", info.name.c_str());
    ImGui::Text("Driver: %s", info.type.c_str());
    ImGui::Text("Sample rate: %.0f Hz", info.sampleRate);
    ImGui::Text("Buffer: %d samples (output latency ~%.1f ms)", info.bufferSize, info.outputLatencyMs);

    if (rt::kGuardEnabled) {
        ImGui::Separator();
        ImGui::TextDisabled("Debug");
        if (ImGui::Button("Trigger guard test")) audio_.triggerRealtimeGuardTest();
        ImGui::SetItemTooltip("Makes the audio code allocate once. The realtime guard should stop the app.");
    }
}

void DevPanel::openFileDialog()
{
    static const SDL_DialogFileFilter filters[] = {
        {"Audio files", "mp3;wav;flac;ogg;aif;aiff"},
        {"All files", "*"},
    };
    SDL_ShowOpenFileDialog(&DevPanel::onFileChosen, this, window_, filters, 2, nullptr, false);
}

void DevPanel::onFileChosen(void* userdata, const char* const* files, int)
{
    if (files == nullptr || files[0] == nullptr) return; // error or cancelled
    auto* self = static_cast<DevPanel*>(userdata);
    std::lock_guard lock(self->chosenMutex_);
    self->chosenFile_ = files[0]; // UTF-8
}

} // namespace sinter
