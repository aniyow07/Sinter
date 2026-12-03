// Sinter entry point: window, GPU, ImGui and the main loop. Engine work lives in the modules;
// this file only creates them and wires them together.

#include "app/dev_panel.h"
#include "audio/audio_output.h"
#include "audio/mixer.h"
#include "audio/player.h"
#include "audio/tone_generator.h"
#include "session/app_settings.h"
#include "ui/fonts.h"
#include "ui/hardware.h"
#include "ui/help_screen.h"
#include "ui/jam_screen.h"
#include "ui/library_screen.h"
#include "ui/mix_screen.h"
#include "ui/settings_screen.h"
#include "ui/song_picker.h"
#include "ui/start_screen.h"
#include "ui/visual_state.h"
#include "ui/visuals.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"

#include <algorithm>
#include <filesystem>
#include <memory>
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
    SDL_Window* window = SDL_CreateWindow("Sinter", static_cast<int>(1280 * scale), static_cast<int>(800 * scale),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window == nullptr) return fail("SDL_CreateWindow");
    SDL_Rect usable;  // not larger than the screen
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable))
        SDL_SetWindowSize(window, std::min(static_cast<int>(1280 * scale), usable.w * 9 / 10),
                          std::min(static_cast<int>(800 * scale), usable.h * 9 / 10));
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

    // Beat-reactive background, drawn before the panels (released before the GPU device).
    auto visuals = std::make_unique<sinter::ui::Visuals>(gpu, static_cast<int>(initInfo.ColorTargetFormat));
    sinter::ui::VisualState visualState;

    // Sources must outlive the AudioOutput that plays them, so they are declared first.
    sinter::ToneGenerator tone;
    sinter::Player player;
    sinter::Mixer mixer;
    sinter::AudioOutput audio;
    audio.addSource(tone);
    audio.addSource(player);
    audio.addSource(mixer);
    sinter::DevPanel panel(window, audio, tone, player, mixer, audio.open());
    panel.setVisualsStatus(visuals->status());

    // Development layout, as the models: the fonts are read from the source tree.
    const sinter::ui::Fonts fonts(std::filesystem::path(SINTER_SOURCE_DIR) / "assets" / "fonts");
    const auto settingsFile = sinter::library::Library::defaultCacheDir() / "settings.json";
    sinter::session::AppSettings settings = sinter::session::loadSettings(settingsFile);
    enum class Screen { Start, Settings, Jam, Songs, Library, Mix, Visuals, Help, Panel };  // Panel: the debug panel, F12
    Screen screen = Screen::Start;
    Screen beforeLibrary = Screen::Start;  // where Back goes
    Screen beforePanel = Screen::Start;
    bool settingsChanged = false;
    sinter::ui::StartScreen startScreen;
    sinter::ui::JamScreen jamScreen;
    sinter::ui::SongPicker songPicker;
    sinter::ui::LibraryScreen libraryScreen;
    sinter::ui::MixScreen mixScreen;
    sinter::ui::HelpScreen helpScreen;
    sinter::ui::SettingsScreen settingsScreen;
    bool opened = false;  // a project was just opened: without songs, choose them first

    bool done = false;
    while (!done) {
        SDL_Event event;
        bool dropped = false;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) done = true;
            if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {  // songs dropped on the window
                panel.importFile(event.drop.data);
                dropped = true;
            }
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                done = true;
        }
        if (dropped && screen != Screen::Library && screen != Screen::Panel) {  // the library shows how they come along
            beforeLibrary = screen;
            screen = Screen::Library;
        }
        player.update(); // finish loads and free old songs, even while minimized
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            panel.releaseHold(); // no key events are read here
            SDL_Delay(10);
            continue;
        }

        // On the pads Space plays: it must not also press the key used last.
        if (screen == Screen::Jam) io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        else io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        panel.mix().setGuitarAndPiano(settings.guitarAndPiano);
        const sinter::session::AppSettings before = settings;
        panel.setSoundDelay(settings.soundDelayMs);
        panel.setHoldKeys(screen == Screen::Jam || screen == Screen::Mix || screen == Screen::Visuals || screen == Screen::Panel);
        panel.setHeldOnScreen(screen == Screen::Mix ? mixScreen.heldEffects() : screen == Screen::Jam ? jamScreen.heldEffects() : 0u);
        panel.mix().setDragging(ImGui::IsMouseDown(ImGuiMouseButton_Left));
        panel.update();
        if (ImGui::IsKeyPressed(ImGuiKey_F12, false)) {
            if (screen == Screen::Panel) {
                screen = beforePanel;
            } else {
                beforePanel = screen;
                screen = Screen::Panel;
            }
        }
        if (screen == Screen::Panel) {
            ImGui::SetNextWindowPos(ImVec2(20 * scale, 60 * scale), ImGuiCond_FirstUseEver);
            panel.draw();
            settings.soundDelayMs = panel.soundDelay();
            ImGui::SetNextWindowPos(ImVec2(20 * scale, 10 * scale));
            ImGui::Begin("back", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove);
            if (ImGui::Button("Back (F12)")) screen = beforePanel;
            ImGui::End();
        } else if (screen == Screen::Visuals) {
            ImGui::SetNextWindowPos(ImVec2(20 * scale, 20 * scale));
            ImGui::Begin("back", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                                              ImGuiWindowFlags_NoBackground);
            if (!visuals->available()) ImGui::TextUnformatted("Visuals are not available here.");
            if (ImGui::Button("Back (Esc)") || ImGui::IsKeyPressed(ImGuiKey_Escape)) screen = Screen::Mix;
            ImGui::End();
        } else {
            sinter::ui::Hardware hw(fonts, sinter::ui::themeById(settings.theme), sinter::ui::fontSetById(settings.fonts),
                                    settings.textSize);
            hw.begin("screen");
            if (screen == Screen::Start) {
                using Action = sinter::ui::StartScreen::Action;
                const Action action = startScreen.draw(hw, panel.projects());
                if (action == Action::OpenedProject) {
                    screen = Screen::Jam;
                    opened = true;
                }
                else if (action == Action::Library) {
                    beforeLibrary = Screen::Start;
                    screen = Screen::Library;
                }
                else if (action == Action::Settings) screen = Screen::Settings;
            } else if (screen == Screen::Jam) {
                using Action = sinter::ui::JamScreen::Action;
                const auto& heard = panel.visualInput();
                const Action action = jamScreen.draw(
                    hw, {panel.mix(), panel.projects(), mixer, settings, {heard.playing, heard.beat, heard.beatsPerBar}, panel.heldEffects()});
                if (action == Action::Projects) {
                    screen = Screen::Start;
                    startScreen.show();
                } else if (action == Action::Mix) {
                    screen = Screen::Mix;
                } else if (action == Action::Help) {
                    screen = Screen::Help;
                } else if (action == Action::Songs || (opened && !panel.projects().opening() && panel.mix().projectSongs().empty())) {
                    screen = Screen::Songs;
                }
                if (!panel.projects().opening()) opened = false;
            } else if (screen == Screen::Songs) {
                using Action = sinter::ui::SongPicker::Action;
                const Action action = songPicker.draw(hw, panel.mix());
                if (action == Action::Done) screen = Screen::Jam;
                else if (action == Action::Library) {
                    beforeLibrary = Screen::Songs;
                    screen = Screen::Library;
                }
            } else if (screen == Screen::Library) {
                using Action = sinter::ui::LibraryScreen::Action;
                const bool exporting = panel.exporter().status().state == sinter::Exporter::State::Running;
                const Action action = libraryScreen.draw(hw, {panel.library(), panel.mix(), player, mixer.playing(), exporting});
                if (action == Action::Import) panel.chooseImports();
                if (action == Action::Back) {
                    screen = beforeLibrary;
                    if (screen == Screen::Start) startScreen.show();
                }
            } else if (screen == Screen::Help) {
                if (helpScreen.draw(hw)) screen = Screen::Jam;
            } else if (screen == Screen::Mix) {
                using Action = sinter::ui::MixScreen::Action;
                const Action action = mixScreen.draw(hw, {panel.mix(), mixer, panel.exporter(), settings, panel.heldEffects()});
                if (action == Action::Back) screen = Screen::Jam;
                if (action == Action::Visuals) screen = Screen::Visuals;
            } else if (settingsScreen.draw(hw, settings)) {
                screen = Screen::Start;
                startScreen.show();
            }
            hw.end();
        }
        settingsChanged = settingsChanged || settings != before;
        if (settingsChanged && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {  // not while a slider moves
            sinter::session::saveSettings(settingsFile, settings);
            settingsChanged = false;
        }

        ImGui::Render();
        ImDrawData* drawData = ImGui::GetDrawData();
        const bool minimized = drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f;

        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu);
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0, height = 0;
        SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &swapchain, &width, &height);
        if (swapchain != nullptr && !minimized) {
            const bool showVisuals = visuals->available() && (screen == Screen::Visuals || (screen == Screen::Panel && panel.visualsOn()));
            if (showVisuals) {
                visualState.update(panel.visualInput(), io.DeltaTime, static_cast<float>(SDL_GetTicks()) / 1000.0f);
                visualState.setSize(static_cast<float>(width), static_cast<float>(height));
            }
            ImGui_ImplSDLGPU3_PrepareDrawData(drawData, cmd);
            SDL_GPUColorTargetInfo target = {};
            target.texture = swapchain;
            target.clear_color = SDL_FColor{0.08f, 0.08f, 0.10f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
            if (showVisuals) visuals->draw(cmd, pass, visualState.params());
            ImGui_ImplSDLGPU3_RenderDrawData(drawData, cmd, pass);
            SDL_EndGPURenderPass(pass);
        }
        SDL_SubmitGPUCommandBuffer(cmd);
    }

    audio.close(); // stop the audio thread before the sources are destroyed

    SDL_WaitForGPUIdle(gpu);
    visuals.reset();
    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();
    SDL_ReleaseWindowFromGPUDevice(gpu, window);
    SDL_DestroyGPUDevice(gpu);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
