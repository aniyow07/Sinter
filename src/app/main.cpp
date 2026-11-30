// Sinter app skeleton: an SDL3 window with an ImGui panel and a JUCE test tone.

#include "audio/audio_output.h"
#include "common/realtime_guard.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"

#include <string>

namespace {

int fail(const char* what)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sinter", (std::string(what) + ": " + SDL_GetError()).c_str(), nullptr);
    return 1;
}

} // namespace

int main(int, char**)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return fail("SDL_Init");

    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    SDL_Window* window = SDL_CreateWindow("Sinter", static_cast<int>(960 * scale), static_cast<int>(600 * scale),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window == nullptr) return fail("SDL_CreateWindow");
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    SDL_GPUDevice* gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, true, nullptr);
    if (gpu == nullptr) return fail("SDL_CreateGPUDevice");
    if (!SDL_ClaimWindowForGPUDevice(gpu, window)) return fail("SDL_ClaimWindowForGPUDevice");
    SDL_SetGPUSwapchainParameters(gpu, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // no imgui.ini next to the exe
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().FontScaleDpi = scale;

    ImGui_ImplSDL3_InitForSDLGPU(window);
    ImGui_ImplSDLGPU3_InitInfo initInfo = {};
    initInfo.Device = gpu;
    initInfo.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(gpu, window);
    initInfo.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    initInfo.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    initInfo.PresentMode = SDL_GPU_PRESENTMODE_VSYNC;
    ImGui_ImplSDLGPU3_Init(&initInfo);

    sinter::AudioOutput audio;
    const std::string audioError = audio.open();
    bool toneOn = false;
    float volume = 0.2f;
    audio.setVolume(volume);

    bool done = false;
    while (!done) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) done = true;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                done = true;
        }
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(10);
            continue;
        }

        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(20 * scale, 20 * scale), ImGuiCond_FirstUseEver);
        ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        if (!audioError.empty()) {
            ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Audio device error: %s", audioError.c_str());
        } else {
            if (ImGui::Button(toneOn ? "Stop tone" : "Play tone (440 Hz)")) {
                toneOn = !toneOn;
                audio.setToneOn(toneOn);
            }
            if (ImGui::SliderFloat("Volume", &volume, 0.0f, 1.0f)) audio.setVolume(volume);

            const auto info = audio.deviceInfo();
            ImGui::Separator();
            ImGui::Text("Device: %s", info.name.c_str());
            ImGui::Text("Driver: %s", info.type.c_str());
            ImGui::Text("Sample rate: %.0f Hz", info.sampleRate);
            ImGui::Text("Buffer: %d samples (output latency ~%.1f ms)", info.bufferSize, info.outputLatencyMs);

            if (sinter::rt::kGuardEnabled) {
                ImGui::Separator();
                ImGui::TextDisabled("Debug");
                if (ImGui::Button("Trigger guard test")) audio.triggerRealtimeGuardTest();
                ImGui::SetItemTooltip("Makes the audio code allocate once. The realtime guard should stop the app.");
            }
        }
        ImGui::Separator();
        ImGui::Text("UI: %.1f FPS", io.Framerate);
        ImGui::End();

        ImGui::Render();
        ImDrawData* drawData = ImGui::GetDrawData();
        const bool minimized = drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f;

        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu);
        SDL_GPUTexture* swapchain = nullptr;
        SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &swapchain, nullptr, nullptr);
        if (swapchain != nullptr && !minimized) {
            ImGui_ImplSDLGPU3_PrepareDrawData(drawData, cmd);
            SDL_GPUColorTargetInfo target = {};
            target.texture = swapchain;
            target.clear_color = SDL_FColor{0.08f, 0.08f, 0.10f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
            ImGui_ImplSDLGPU3_RenderDrawData(drawData, cmd, pass);
            SDL_EndGPURenderPass(pass);
        }
        SDL_SubmitGPUCommandBuffer(cmd);
    }

    audio.close();

    SDL_WaitForGPUIdle(gpu);
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    SDL_ReleaseWindowFromGPUDevice(gpu, window);
    SDL_DestroyGPUDevice(gpu);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
