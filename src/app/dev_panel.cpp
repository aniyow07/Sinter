#include "app/dev_panel.h"

#include "audio/audio_output.h"
#include "audio/player.h"
#include "audio/tone_generator.h"
#include "common/realtime_guard.h"

#include <SDL3/SDL.h>

#include "imgui.h"

#include <chrono>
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

// Development layout: models/ and data/ in the source tree (the real app gets its own folders later).
const std::filesystem::path kRepo = SINTER_SOURCE_DIR;
const char* const kStemNames[] = {"vocals", "drums", "bass", "other"};

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::filesystem::path fromUtf8(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

template <typename T>
bool isReady(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

} // namespace

DevPanel::DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player,
                   std::string audioError)
    : window_(window), audio_(audio), tone_(tone), player_(player), audioError_(std::move(audioError)),
      splitter_(kRepo / "models")
{
    tone_.setVolume(toneVolume_);
}

void DevPanel::draw()
{
    {
        std::lock_guard lock(chosenMutex_);
        if (!chosenFile_.empty()) {
            player_.load(chosenFile_);
            songPath_ = chosenFile_;
            splitMessage_.clear();
            chosenFile_.clear();
        }
    }

    ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    if (!audioError_.empty()) {
        ImGui::TextColored(kErrorColor, "Audio device error: %s", audioError_.c_str());
    } else {
        drawPlayer();
        ImGui::Separator();
        drawStems();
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

std::filesystem::path DevPanel::stemsFolder() const
{
    return kRepo / "data" / "stems" / fromUtf8(songPath_).stem();
}

void DevPanel::startSplit()
{
    splitError_ = false;
    splitMessage_ = "decoding...";
    decoding_ = std::async(std::launch::async, [path = songPath_] {
        DecodeResult r = decodeAudioFile(path);
        if (r.audio) {
            *r.audio = resample(*r.audio, 44100.0);
            auto& ch = r.audio->channels;
            if (ch.size() == 1) ch.push_back(ch[0]);
            ch.resize(2);
        }
        return r;
    });
}

void DevPanel::drawStems()
{
    // Move finished background work along.
    if (isReady(decoding_)) {
        DecodeResult r = decoding_.get();
        if (r.audio) {
            splitter_.start(std::move(r.audio->channels));
        } else {
            splitError_ = true;
            splitMessage_ = r.error;
        }
    }
    const auto progress = splitter_.progress();
    if (progress.state == separation::StemSplitter::State::Failed && !splitError_) {
        splitError_ = true;
        splitMessage_ = "split failed: " + progress.error;
    }
    if (auto stems = splitter_.takeResult()) {
        char text[160];
        std::snprintf(text, sizeof(text), "split on the %s in %.0f s, writing...",
                      stems->device == separation::Device::Gpu ? "GPU" : "CPU", stems->seconds);
        splitMessage_ = text;
        if (!stems->gpuError.empty()) splitMessage_ += " (GPU not used: " + stems->gpuError + ")";
        writing_ = std::async(std::launch::async, [folder = stemsFolder(), s = std::move(*stems)]() mutable {
            separation::Planar* parts[] = {&s.vocals, &s.drums, &s.bass, &s.other};
            for (int i = 0; i < 4; ++i) {
                AudioData audio;
                audio.sampleRate = 44100.0;
                audio.channels = std::move(*parts[i]);
                const std::string error = writeWavFile(utf8(folder / (std::string(kStemNames[i]) + ".wav")), audio);
                if (!error.empty()) return error;
            }
            return std::string();
        });
    }
    if (isReady(writing_)) {
        const std::string error = writing_.get();
        splitError_ = !error.empty();
        splitMessage_ = error.empty() ? splitMessage_.substr(0, splitMessage_.find(", writing")) + ", saved" : error;
    }

    ImGui::TextDisabled("Stems");
    const bool running = decoding_.valid() || writing_.valid() ||
                         progress.state == separation::StemSplitter::State::Running;
    ImGui::BeginDisabled(songPath_.empty() || running);
    if (ImGui::Button("Split song")) startSplit();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Splits the open song into vocals, drums, bass and other (BS-RoFormer + htdemucs_ft).");
    if (progress.state == separation::StemSplitter::State::Running) {
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) splitter_.cancel();
        const std::string label = separation::StemSplitter::stepName(progress.step);
        ImGui::ProgressBar(static_cast<float>(progress.fraction), ImVec2(-1.0f, 0.0f), label.c_str());
    }
    if (progress.state == separation::StemSplitter::State::Cancelled && splitMessage_ == "decoding...")
        splitMessage_ = "cancelled";
    if (!splitMessage_.empty()) {
        if (splitError_) ImGui::TextColored(kErrorColor, "%s", splitMessage_.c_str());
        else ImGui::TextUnformatted(splitMessage_.c_str());
    }

    // Play a stem on its own (through the song player) once its file exists.
    if (songPath_.empty() || running) return;
    const auto folder = stemsFolder();
    bool first = true;
    for (const char* name : kStemNames) {
        const auto path = folder / (std::string(name) + ".wav");
        if (!std::filesystem::exists(path)) continue;
        if (!first) ImGui::SameLine();
        first = false;
        if (ImGui::Button((std::string("Play ") + name).c_str())) player_.load(utf8(path));
    }
    if (!first) {
        ImGui::SameLine();
        if (ImGui::Button("Play mix")) player_.load(songPath_);
    }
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
