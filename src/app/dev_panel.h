#pragma once

// DevPanel: the temporary test-bench panel used while building Step 1
// (tone, song player, device info, debug buttons). The real UI replaces it later.

#include "audio/exporter.h"
#include "audio/mixer.h"
#include "library/library.h"
#include "library/suggestions.h"
#include "project/project_store.h"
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
    ~DevPanel();  // saves the open project

    // Main thread, once per frame between ImGui::NewFrame() and ImGui::Render().
    void draw();
    // What the background visuals show this frame (updated by draw()).
    const ui::VisualInput& visualInput() const noexcept { return visualInput_; }
    bool visualsOn() const noexcept { return visualsOn_; }
    void releaseHold();  // nothing is held any more (the window was minimized)
    void setVisualsStatus(std::string status) { visualsStatus_ = std::move(status); }

private:
    // The open project (dev_panel_project.cpp).
    void drawProject();
    void updateProject();  // once per frame: opens, finds songs, autosaves
    void openProject(const std::filesystem::path& file);
    void newProject(bool keepMix);
    void applyProject(const project::Project& p);  // the mixer must be stopped, nothing loading
    project::Project captureProject() const;       // the mix as it is now
    bool saveProject();                            // if something changed; false + projectError_
    const library::SongEntry* songByHash(const std::string& hash) const;  // if the mixer can use it
    const library::SongEntry* songByTicket(std::int64_t ticket) const;

    void drawPlayer();
    void drawLibrary();
    void drawDeleteSong(const library::SongEntry& song);  // the button and its "are you sure?"
    void drawSectionEditor(const library::SongEntry& song);  // inside a popup
    void drawMixer();
    void drawSlotFit(const library::SongEntry& master, int slotIndex);  // "fit 0.82" + breakdown
    void drawSlotSuggestions(const library::SongEntry& master, int slotIndex);  // inside a popup
    void addSlot(library::Role role);  // the first free slot, empty, at full gain
    void removeSlot(int slotIndex);    // fades it out now if playing (Mixer::remove)
    void drawRecorder();
    // `makeJob` (asked when the button is pressed): the mix as set up now; the rest is filled in.
    void drawExport(bool ready, const std::function<ExportJob()>& makeJob);
    void updateSync();  // once per frame: the heard beat and slot levels, for the panel and the visuals
    void drawSync();    // the heard beat flashing, slot levels, latency calibration
    void updateHoldKeys();  // once per frame: keys 1/2/3 held -> Mixer::setHoldEffect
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

    project::ProjectStore projects_{project::ProjectStore::defaultFolder()};
    std::filesystem::path projectFile_;  // the open project (empty: none)
    project::Project project_;           // as last saved
    project::Project lastSeen_;          // the mix in the last frame, changed at changedAt_
    double changedAt_ = 0.0;
    std::optional<project::Project> openRequested_;  // put in place once the mixer is silent
    std::filesystem::path openRequestedFile_;
    project::SongRef masterWanted_;      // as MixSlot::wanted
    std::vector<project::ProjectStore::Entry> projectList_;  // for the open list
    std::array<char, 128> projectName_{};                    // while renaming
    std::string projectError_;

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    // Mixer: up to Mixer::kSlots slots, grouped by role (groove, low end, lead, texture), each a
    // stem of any song, locked to the master song's tempo and key. A slot's index is its mixer
    // slot; unused ones play silence. First open: one slot per role.
    struct MixSlot {
        bool used = false;        // shown in the mixer (added, not removed)
        library::Role role = library::Role::Groove;
        std::int64_t ticket = 0;  // song (0 = empty)
        int stem = 0;             // index into the song's stems
        float gain = 1.0f;
        bool mute = false;
        // What the project names here: follows the choices above; kept while its song is missing.
        project::Slot wanted;
        int section = -1;         // index into the song's sections, -1 = the whole song
        // What the mixer has (or is loading) for this slot; a different song or stem while
        // playing loads it and swaps it in at the next bar line, a different section moves
        // there at the next phrase line.
        std::int64_t playingTicket = 0;
        int playingStem = -1;
        int playingSection = -1;
        // A swap being decoded; kept after the slot is removed (a future's destructor waits),
        // its result dropped when ready.
        std::future<std::optional<PartSource>> swapLoading;
    };
    ImVec2 panelPos_{0.0f, 0.0f};  // the panel's place in the last frame, for its largest size
    std::int64_t mixMaster_ = 0;  // song ticket (0 = none chosen)
    std::array<MixSlot, Mixer::kSlots> mixSlots_{};
    bool mixClicks_ = true;
    bool mixMatched_ = true;  // loudness matching (Mixer::setMatched)
    int mixPhraseBars_ = 4;   // section changes land every 4 or 8 bars (Mixer::setPhraseBars)
    std::future<Mixer::Setup> mixLoading_;  // decoding the stems
    std::vector<library::Suggestion> suggestions_;  // for the open "suggest" popup
    std::string suggestionsFor_;                    // the slot and mix they were worked out for
    std::string mixError_;
    float meterPeak_ = 0.0f;       // output peak, falling slowly
    float meterReduction_ = 0.0f;  // limiter gain reduction (dB), held briefly

    // Latency calibration (Bluetooth headphones): added to the device's reported latency.
    float syncCalibrationMs_ = 0.0f;
    std::array<float, Mixer::kSlots> slotMeters_{};  // slot levels, falling slowly
    double deviceLatencyMs_ = 0.0;
    double syncBpm_ = 0.0;
    ui::VisualInput visualInput_;
    bool visualsOn_ = true;
    // Hold-to-play effects: the key held most recently wins (0 none, 1 stutter, 2 filter, 3 tape stop).
    int holdKey_ = 0;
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
