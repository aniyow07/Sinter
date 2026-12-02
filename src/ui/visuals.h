#pragma once

// Visuals: the beat-reactive background (docs/DESIGN.md, Features 9), drawn with one
// full-screen shader (shaders/visuals.hlsl) in the frame's render pass, before ImGui.
// What it shows comes from VisualState (ui/visual_state.h); this class only owns the GPU
// pipeline. UI thread only. Reads nothing from the audio thread itself.
//
// DXIL shaders only for now: on another GPU backend (Vulkan) available() is false and draw()
// does nothing.

#include "ui/visual_state.h"

#include <string>

struct SDL_GPUDevice;
struct SDL_GPUCommandBuffer;
struct SDL_GPURenderPass;
struct SDL_GPUGraphicsPipeline;

namespace sinter::ui {

class Visuals {
public:
    // `colourFormat`: the swapchain's SDL_GPUTextureFormat.
    Visuals(SDL_GPUDevice* device, int colourFormat);
    ~Visuals();
    Visuals(const Visuals&) = delete;
    Visuals& operator=(const Visuals&) = delete;

    bool available() const noexcept { return pipeline_ != nullptr; }
    // "direct3d12" when working, else why the visuals are off (for the panel).
    const std::string& status() const noexcept { return status_; }
    // Inside `pass` (on `cmd`), before anything else is drawn. `params.width/height` = target size.
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const VisualParams& params) const;

private:
    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* pipeline_ = nullptr;
    std::string status_;
};

}  // namespace sinter::ui
