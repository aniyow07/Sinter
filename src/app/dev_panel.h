#pragma once

// DevPanel: the temporary test-bench panel used while building Step 1
// (tone, song player, device info, debug buttons). The real UI replaces it later.

#include "audio/mixer.h"
#include "library/library.h"
#include "library/suggestions.h"
#include "ui/library_map.h"

#include <array>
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

    // Main thread, once per frame between ImGui::NewFrame() and ImGui::Render().
    void draw();

private:
    void drawPlayer();
    void drawLibrary();
    void drawSectionEditor(const library::SongEntry& song);  // inside a popup
    void drawMixer();
    void drawSlotFit(const library::SongEntry& master, int slotIndex);  // "fit 0.82" + breakdown
    void drawSlotSuggestions(const library::SongEntry& master, int slotIndex);  // inside a popup
    void drawRecorder();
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

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    // Mixer: four slots, each a stem of any song, locked to the master song's tempo and key.
    struct MixSlot {
        std::int64_t ticket = 0;  // song (0 = empty)
        int stem = 0;             // index into the song's stems
        float gain = 1.0f;
        bool mute = false;
        int section = -1;         // index into the song's sections, -1 = the whole song
        // What the mixer has (or is loading) for this slot; a different song or stem while
        // playing loads it and swaps it in at the next bar line, a different section moves
        // there at the next phrase line.
        std::int64_t playingTicket = 0;
        int playingStem = -1;
        int playingSection = -1;
        std::future<std::optional<PartSource>> swapLoading;
    };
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

    // Recording the mixer to files (Mixer::recorder()).
    int recordFormat_ = 0;         // Recorder::Format: 0 WAV, 1 FLAC
    bool recordStems_ = false;

    bool toneOn_ = false;
    float toneVolume_ = 0.2f;

    // The file dialog may answer on another thread.
    std::mutex chosenMutex_;
    std::string chosenFile_;
    std::vector<std::string> chosenImports_;
};

} // namespace sinter
