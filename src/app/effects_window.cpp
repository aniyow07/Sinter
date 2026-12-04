#include "app/effects_window.h"

#include "ui/effect_keys.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"

#include <cmath>
#include <utility>

namespace sinter {

namespace {

// Makes `context` current for its lifetime, and puts the one before back.
class UseContext {
public:
    explicit UseContext(ImGuiContext* context) : before_(ImGui::GetCurrentContext()) { ImGui::SetCurrentContext(context); }
    ~UseContext() { ImGui::SetCurrentContext(before_); }
    UseContext(const UseContext&) = delete;
    UseContext& operator=(const UseContext&) = delete;

private:
    ImGuiContext* before_;
};

bool isKey(const SDL_Event& e)
{
    return e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_TEXT_INPUT || e.type == SDL_EVENT_TEXT_EDITING;
}

}  // namespace

EffectsWindow::EffectsWindow(SDL_GPUDevice* gpu, std::filesystem::path fontFolder) : gpu_(gpu), fontFolder_(std::move(fontFolder)) {}

EffectsWindow::~EffectsWindow() { close(); }

bool EffectsWindow::open(const Place& place)
{
    if (isOpen()) return true;
    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    const bool kept = place.w > 0 && place.h > 0;
    const int w = kept ? place.w : static_cast<int>(ui::kEffectsFace.width * scale);
    const int h = kept ? place.h : static_cast<int>(ui::kEffectsFace.height * scale);
    window_ = SDL_CreateWindow("Sinter effects", w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window_ == nullptr) return false;
    SDL_SetWindowMinimumSize(window_, 320, 200);  // kept in the settings from 320 x 160
    if (kept) {
        // Back where it was, if that is still on a screen.
        const SDL_Point corner{place.x, place.y};
        int count = 0;
        bool shown = false;
        if (SDL_DisplayID* displays = SDL_GetDisplays(&count)) {
            for (int i = 0; i < count && !shown; ++i) {
                SDL_Rect bounds;
                shown = SDL_GetDisplayUsableBounds(displays[i], &bounds) && SDL_PointInRect(&corner, &bounds);
            }
            SDL_free(displays);
        }
        if (shown) SDL_SetWindowPosition(window_, place.x, place.y);
    }
    SDL_ShowWindow(window_);
    if (!SDL_ClaimWindowForGPUDevice(gpu_, window_)) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        return false;
    }
    // Only the main window waits for the screen: a second window waiting too halves the frames of
    // both. Mailbox shows the newest frame without waiting; else immediate (may tear, it is small).
    const SDL_GPUPresentMode present = SDL_WindowSupportsGPUPresentMode(gpu_, window_, SDL_GPU_PRESENTMODE_MAILBOX)
                                           ? SDL_GPU_PRESENTMODE_MAILBOX
                                           : SDL_GPU_PRESENTMODE_IMMEDIATE;
    SDL_SetGPUSwapchainParameters(gpu_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, present);

    context_ = ImGui::CreateContext();
    UseContext use(context_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().FontScaleDpi = scale;
    ImGui_ImplSDL3_InitForSDLGPU(window_);
    ImGui_ImplSDLGPU3_InitInfo info = {};
    info.Device = gpu_;
    info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu_, window_);
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    info.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    info.PresentMode = present;
    ImGui_ImplSDLGPU3_Init(&info);
    fonts_ = std::make_unique<ui::Fonts>(fontFolder_);  // into this context's atlas
    closeWanted_ = false;
    return true;
}

void EffectsWindow::close()
{
    if (!isOpen()) return;
    place_ = place();
    SDL_WaitForGPUIdle(gpu_);
    {
        UseContext use(context_);
        ImGui_ImplSDLGPU3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        fonts_.reset();
    }
    ImGui::DestroyContext(context_);
    context_ = nullptr;
    SDL_ReleaseWindowFromGPUDevice(gpu_, window_);
    SDL_DestroyWindow(window_);
    window_ = nullptr;
    closeWanted_ = false;
}

EffectsWindow::Place EffectsWindow::place() const
{
    if (!isOpen()) return place_;
    Place p;
    SDL_GetWindowPosition(window_, &p.x, &p.y);
    SDL_GetWindowSize(window_, &p.w, &p.h);
    return p;
}

bool EffectsWindow::handle(SDL_Event& event, SDL_Window* main)
{
    if (!isOpen() || SDL_GetWindowFromEvent(&event) != window_) return false;
    if (isKey(event)) {  // for the main window to read
        // Shift and Ctrl also here: Shift-click and Ctrl-drag on the keys of this window.
        const bool modifier = (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                              (event.key.key == SDLK_LSHIFT || event.key.key == SDLK_RSHIFT || event.key.key == SDLK_LCTRL ||
                               event.key.key == SDLK_RCTRL);
        if (modifier) {
            UseContext use(context_);
            ImGui_ImplSDL3_ProcessEvent(&event);
        }
        const SDL_WindowID id = SDL_GetWindowID(main);
        if (event.type == SDL_EVENT_TEXT_INPUT) event.text.windowID = id;
        else if (event.type == SDL_EVENT_TEXT_EDITING) event.edit.windowID = id;
        else event.key.windowID = id;
        return false;
    }
    if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) closeWanted_ = true;
    UseContext use(context_);
    ImGui_ImplSDL3_ProcessEvent(&event);
    return true;
}

void EffectsWindow::frame(const ui::Theme& theme, const ui::FontSet& set, float textSize, const std::function<void(ui::Hardware&)>& draw)
{
    if (!isOpen() || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0) return;
    UseContext use(context_);
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    {
        ui::Hardware hw(*fonts_, theme, set, textSize);
        hw.begin("effects", ui::kEffectsFace);
        draw(hw);
        hw.end();
    }
    ImGui::Render();
    ImDrawData* data = ImGui::GetDrawData();

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu_);
    if (cmd == nullptr) return;
    SDL_GPUTexture* swapchain = nullptr;
    Uint32 width = 0, height = 0;
    // Not waiting: the main window already waits for the screen, waiting twice would halve the frames.
    if (SDL_AcquireGPUSwapchainTexture(cmd, window_, &swapchain, &width, &height) && swapchain != nullptr && data->DisplaySize.x > 0.0f) {
        const bool fits = static_cast<Uint32>(std::lround(data->DisplaySize.x * data->FramebufferScale.x)) == width &&
                          static_cast<Uint32>(std::lround(data->DisplaySize.y * data->FramebufferScale.y)) == height;
        ImGui_ImplSDLGPU3_PrepareDrawData(data, cmd);
        SDL_GPUColorTargetInfo target = {};
        target.texture = swapchain;
        target.clear_color = SDL_FColor{0.08f, 0.08f, 0.10f, 1.0f};
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
        if (fits) ImGui_ImplSDLGPU3_RenderDrawData(data, cmd, pass);
        SDL_EndGPURenderPass(pass);
    }
    SDL_SubmitGPUCommandBuffer(cmd);
}

}  // namespace sinter
