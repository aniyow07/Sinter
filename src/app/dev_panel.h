#pragma once

// DevPanel: the temporary test-bench panel used while building Step 1
// (tone, song player, device info, debug buttons). The real UI replaces it later.

#include "audio/audio_file.h"
#include "separation/stem_splitter.h"

#include <filesystem>
#include <future>
#include <mutex>
#include <string>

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
    void drawStems();
    void startSplit();
    std::filesystem::path stemsFolder() const;
    void drawTone();
    void drawDevice();
    void openFileDialog();
    static void onFileChosen(void* userdata, const char* const* files, int filter);

    SDL_Window* window_;
    AudioOutput& audio_;
    ToneGenerator& tone_;
    Player& player_;
    std::string audioError_;

    std::string songPath_; // UTF-8 path of the song last opened

    // Stem splitting: decode (background) -> StemSplitter (background) -> write WAVs (background).
    separation::StemSplitter splitter_;
    std::future<DecodeResult> decoding_;
    std::future<std::string> writing_;  // error text, empty on success
    std::string splitMessage_;
    bool splitError_ = false;

    float seekDrag_ = -1.0f; // seconds while the position bar is being dragged, else -1

    bool toneOn_ = false;
    float toneVolume_ = 0.2f;

    // The file dialog may answer on another thread.
    std::mutex chosenMutex_;
    std::string chosenFile_;
};

} // namespace sinter
