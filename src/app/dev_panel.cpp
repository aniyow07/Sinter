#include "app/dev_panel.h"

#include "analysis/beat_tracker.h"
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

// Development layout: the models are read from the source tree (the real app ships them later).
const std::filesystem::path kRepo = SINTER_SOURCE_DIR;

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::vector<Player::Click> clicksFor(const library::BeatRecord& beats)
{
    std::vector<Player::Click> clicks;
    clicks.reserve(beats.beats.size());
    for (const double t : beats.beats) clicks.push_back({t, false});
    for (const auto i : beats.downbeats) clicks[static_cast<size_t>(i)].beatOne = true;
    return clicks;
}

} // namespace

DevPanel::DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player,
                   std::string audioError)
    : window_(window), audio_(audio), tone_(tone), player_(player), audioError_(std::move(audioError)),
      library_(library::Library::defaultSettings(library::Library::defaultCacheDir(), kRepo / "models"))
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
        for (const auto& path : chosenImports_) library_.import(path);
        chosenImports_.clear();
    }

    ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    if (!audioError_.empty()) {
        ImGui::TextColored(kErrorColor, "Audio device error: %s", audioError_.c_str());
    } else {
        drawPlayer();
        ImGui::Separator();
        drawLibrary();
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

void DevPanel::drawLibrary()
{
    library_.update();

    ImGui::TextDisabled("Library");
    if (ImGui::Button("Import songs...")) openImportDialog();
    ImGui::SetItemTooltip("Splits each song into vocals, drums, bass and other (BS-RoFormer + htdemucs_ft)\n"
                          "and finds every beat and Beat 1 (Beat This!). Songs already done load instantly.");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", utf8(library::Library::defaultCacheDir()).c_str());

    using State = library::SongEntry::State;
    const auto& songs = library_.songs();
    if (songs.empty()) {
        ImGui::TextUnformatted("No songs yet.");
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("songs", 5, flags)) return;
    ImGui::TableSetupColumn("Song", ImGuiTableColumnFlags_WidthFixed, 260.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Length");
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 200.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Beats");
    ImGui::TableSetupColumn("Play");
    ImGui::TableHeadersRow();
    for (const auto& song : songs) {
        ImGui::PushID(static_cast<int>(song.ticket));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(song.title.c_str());
        ImGui::SetItemTooltip("%s", song.path.c_str());
        ImGui::TableNextColumn();
        if (song.durationSeconds > 0.0) ImGui::TextUnformatted(formatTime(song.durationSeconds).c_str());
        ImGui::TableNextColumn();
        switch (song.state) {
        case State::Queued:    ImGui::TextUnformatted("queued"); break;
        case State::Checking:  ImGui::TextUnformatted("checking..."); break;
        case State::FindingBeats: ImGui::TextUnformatted("finding beats..."); break;
        case State::Splitting: ImGui::ProgressBar(static_cast<float>(song.progress), ImVec2(-1.0f, 0.0f), "splitting"); break;
        case State::Ready:     ImGui::TextUnformatted(song.fromCache ? "ready (cached)" : "ready"); break;
        case State::Failed:
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.error.c_str());
            break;
        }
        ImGui::TableNextColumn();
        if (song.beats) {
            const double bpm = analysis::medianBpm(song.beats->beats);
            ImGui::Text("%.1f BPM", bpm);
            ImGui::SetItemTooltip("%zu beats, %zu Beat 1s (%s)", song.beats->beats.size(), song.beats->downbeats.size(),
                                  song.beats->modelVersion.c_str());
        } else if (!song.beatError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.beatError.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(player_.isLoading());
        if (ImGui::SmallButton("mix")) player_.load(song.path);
        if (song.beats) {
            ImGui::SameLine();
            if (ImGui::SmallButton("mix + clicks")) player_.load(song.path, 1.0f, clicksFor(*song.beats));
            ImGui::SetItemTooltip("The song with a click on every beat; Beat 1 clicks are higher and louder.");
        }
        if (song.state == State::Ready)
            for (const auto& stem : song.stems) {
                ImGui::SameLine();
                if (ImGui::SmallButton(stem.type.c_str())) player_.load(utf8(library_.stemPath(stem)), stem.gain);
            }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void DevPanel::openImportDialog()
{
    static const SDL_DialogFileFilter filters[] = {
        {"Audio files", "mp3;wav;flac;ogg;aif;aiff"},
        {"All files", "*"},
    };
    SDL_ShowOpenFileDialog(&DevPanel::onImportChosen, this, window_, filters, 2, nullptr, true);
}

void DevPanel::onImportChosen(void* userdata, const char* const* files, int)
{
    if (files == nullptr) return; // error or cancelled
    auto* self = static_cast<DevPanel*>(userdata);
    std::lock_guard lock(self->chosenMutex_);
    for (; *files != nullptr; ++files) self->chosenImports_.emplace_back(*files); // UTF-8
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
