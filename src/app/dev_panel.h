#pragma once

// DevPanel: the temporary test-bench panel used while building Step 1
// (tone, song player, device info, debug buttons). The real UI replaces it later.

#include "library/library.h"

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
    DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player,
             std::string audioError);

    // Main thread, once per frame between ImGui::NewFrame() and ImGui::Render().
    void draw();

private:
    void drawPlayer();
    void drawLibrary();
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
    std::string audioError_;

    library::Library library_; // songs + cached stems; imports run on its worker thread

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    bool toneOn_ = false;
    float toneVolume_ = 0.2f;

    // The file dialog may answer on another thread.
    std::mutex chosenMutex_;
    std::string chosenFile_;
    std::vector<std::string> chosenImports_;
};

} // namespace sinter
