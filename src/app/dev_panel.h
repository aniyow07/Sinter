#pragma once

// DevPanel: the temporary test-bench panel used while building Step 1
// (tone, song player, device info, debug buttons). The real UI replaces it later.

#include "audio/locked_player.h"
#include "library/library.h"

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
    DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player, LockedPlayer& locked,
             std::string audioError);

    // Main thread, once per frame between ImGui::NewFrame() and ImGui::Render().
    void draw();

private:
    void drawPlayer();
    void drawLibrary();
    void drawLock();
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
    LockedPlayer& locked_;
    std::string audioError_;

    library::Library library_; // songs + cached stems; imports run on its worker thread

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    // Lock test: a stem of one song played at another song's tempo and key.
    std::int64_t lockMaster_ = 0;  // song tickets (0 = none chosen)
    std::int64_t lockPart_ = 0;
    int lockStem_ = 0;             // index into the part song's stems
    bool lockWithMix_ = true;      // also play the master song's mix (on the grid, unshifted)
    bool lockClicks_ = true;
    std::future<LockedPlayer::Setup> lockLoading_;  // decoding the stems
    std::string lockError_;

    bool toneOn_ = false;
    float toneVolume_ = 0.2f;

    // The file dialog may answer on another thread.
    std::mutex chosenMutex_;
    std::string chosenFile_;
    std::vector<std::string> chosenImports_;
};

} // namespace sinter
