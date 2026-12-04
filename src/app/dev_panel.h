#pragma once

// DevPanel: owns the library, the mix and the open project, moves them on every frame, and draws
// the hidden debug panel (F12): the old test bench, with what has no screen (section editor, map,
// roles, tone, device).

#include "audio/exporter.h"
#include "audio/mixer.h"
#include "library/library.h"
#include "session/mix_session.h"
#include "session/project_session.h"
#include "ui/effect_keys.h"
#include "ui/library_map.h"
#include "ui/visual_state.h"

#include <imgui.h>

#include <array>
#include <functional>
#include <future>

#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;

namespace sinter {

class AudioOutput;
class Player;
class ToneGenerator;

class DevPanel {
public:
    DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player, Mixer& mixer,
             std::string audioError);

    // Main thread, once per frame after ImGui::NewFrame(), whatever screen is shown: the library,
    // the mix and the open project move on.
    void update();
    // The old panel, between ImGui::NewFrame() and ImGui::Render().
    void draw();
    // What the background visuals show this frame (updated by draw()).
    const ui::VisualInput& visualInput() const noexcept { return visualInput_; }
    bool visualsOn() const noexcept { return visualsOn_; }
    library::Library& library() noexcept { return library_; }
    Exporter& exporter() noexcept { return exporter_; }
    void chooseImports() { openImportDialog(); }
    void setHoldKeys(bool on) noexcept { holdKeys_ = on; }  // keys 1 to 6; off where numbers are typed
    void setHeldOnScreen(dsp::HoldEffects::Held held) noexcept { screenHold_ = held; }  // each frame
    dsp::HoldEffects::Held heldEffects() const noexcept { return held_; }  // keys and screen
    const std::array<float, Mixer::kSlots>& slotLevels() const noexcept { return slotMeters_; }
    void importFile(const std::string& path) { library_.import(path); }
    void setSoundDelay(float ms) noexcept { syncCalibrationMs_ = ms; }
    float soundDelay() const noexcept { return syncCalibrationMs_; }
    session::MixSession& mix() noexcept { return mix_; }
    session::ProjectSession& projects() noexcept { return projects_; }
    ui::EffectControls& effectControls() noexcept { return effects_; }
    void releaseHold();  // nothing is held any more (the window was minimized)
    void setVisualsStatus(std::string status) { visualsStatus_ = std::move(status); }

private:
    void drawProject();
    void drawPlayer();
    void drawLibrary();
    void drawDeleteSong(const library::SongEntry& song);  // the button and its "are you sure?"
    void drawSectionEditor(const library::SongEntry& song);  // inside a popup
    void drawMixer();
    void drawSlotFit(int slotIndex);  // "fit 0.82" + breakdown
    void drawSlotSuggestions(int slotIndex);  // inside a popup
    void drawRecorder();
    void drawExport(bool ready);
    void updateSync();  // once per frame: the heard beat and slot levels, for the panel and the visuals
    void drawSync();    // the heard beat flashing, slot levels, latency calibration
    void updateHoldKeys();  // once per frame: keys 1 to 6 held -> Mixer::setHoldEffects
    void drawHoldEffects();
    void openImportDialog();
    static void onImportChosen(void* userdata, const char* const* files, int filter);
    void drawTone();
    void drawDevice();
    void openFileDialog();
    static void onFileChosen(void* userdata, const char* const* files, int filter);

    SDL_Window* window_;
    AudioOutput& audio_;
    ToneGenerator& tone_;
    Player& player_;
    Mixer& mixer_;
    std::string audioError_;

    library::Library library_; // songs + cached stems; imports run on its worker thread
    ui::LibraryMap map_;       // the "Map" window

    session::MixSession mix_;          // the mix being made
    session::ProjectSession projects_;  // the open project (saves when destroyed: before mix_)
    std::vector<project::ProjectStore::Entry> projectList_;  // for the open list
    std::array<char, 128> projectName_{};                    // while renaming

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    ImVec2 panelPos_{0.0f, 0.0f};  // the panel's place in the last frame, for its largest size
    float meterPeak_ = 0.0f;       // output peak, falling slowly
    float meterReduction_ = 0.0f;  // limiter gain reduction (dB), held briefly

    // Latency calibration (Bluetooth headphones): added to the device's reported latency.
    float syncCalibrationMs_ = 0.0f;
    std::array<float, Mixer::kSlots> slotMeters_{};  // slot levels, falling slowly
    double deviceLatencyMs_ = 0.0;
    double syncBpm_ = 0.0;
    ui::VisualInput visualInput_;
    bool visualsOn_ = true;
    dsp::HoldEffects::Held held_ = 0;        // what the mixer was told
    dsp::HoldEffects::Held screenHold_ = 0;  // held with the mouse
    dsp::HoldEffects::Held pressed_ = 0;     // pressed while playing: only those count while down
    std::array<int, dsp::HoldEffects::kCount> pressedWith_{};  // by effect: the number key (0 = key 1) that pressed it
    dsp::HoldEffects::Held latched_ = 0;     // turned on with Latch
    dsp::HoldEffects::Held before_ = 0;      // pressed (keys and mouse) in the last frame
    ui::EffectControls effects_;
    bool holdKeys_ = true;
    std::string visualsStatus_;

    // Recording the mixer to files (Mixer::recorder()).
    int recordFormat_ = 0;         // Recorder::Format: 0 WAV, 1 FLAC
    bool recordStems_ = false;

    Exporter exporter_;
    int exportBars_ = 16;
    bool exportFade_ = true;       // over the last 2 bars

    bool toneOn_ = false;
    float toneVolume_ = 0.2f;

    // The file dialog may answer on another thread.
    std::mutex chosenMutex_;
    std::string chosenFile_;
    std::vector<std::string> chosenImports_;
};

} // namespace sinter
