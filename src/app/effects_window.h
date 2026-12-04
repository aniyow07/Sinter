#pragma once

// EffectsWindow: a second window of the app, for the effect keys (ui::drawEffectsWindow), so they
// can sit on another screen. It has its own ImGui context and fonts and shares the GPU device.
// UI thread only. Mouse events go to it; keys pressed while it has the focus are passed to the main
// window, so Space, the number keys and every shortcut work the same from both.

#include "ui/hardware.h"

#include <SDL3/SDL.h>

#include <filesystem>
#include <functional>
#include <memory>

struct ImGuiContext;

namespace sinter {

class EffectsWindow {
public:
    struct Place {  // on the desktop, in screen coordinates; w 0: the usual size, centred
        int x = 0, y = 0, w = 0, h = 0;
    };

    EffectsWindow(SDL_GPUDevice* gpu, std::filesystem::path fontFolder);
    ~EffectsWindow();
    EffectsWindow(const EffectsWindow&) = delete;
    EffectsWindow& operator=(const EffectsWindow&) = delete;

    bool isOpen() const { return window_ != nullptr; }
    bool open(const Place& place);  // false: it could not be made (the app goes on without it)
    void close();                   // also before the GPU device goes; then its place is kept
    Place place() const;            // now, or where it was when closed

    // An event of this window is taken (true). A key event of this window is turned into one of
    // `main`, for the main context to read (false). Closing it asks closeWanted().
    bool handle(SDL_Event& event, SDL_Window* main);
    bool closeWanted() const { return closeWanted_; }

    // One frame: `draw` fills the faceplate. Call with the main context current, after its frame.
    void frame(const ui::Theme& theme, const ui::FontSet& set, float textSize, const std::function<void(ui::Hardware&)>& draw);

private:
    SDL_GPUDevice* gpu_;
    std::filesystem::path fontFolder_;
    SDL_Window* window_ = nullptr;
    ImGuiContext* context_ = nullptr;
    std::unique_ptr<ui::Fonts> fonts_;
    Place place_;
    bool closeWanted_ = false;
};

}  // namespace sinter
