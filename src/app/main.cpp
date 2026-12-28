// Sinter entry point: window, GPU, ImGui and the main loop. Engine work lives in the modules;
// this file only creates them and wires them together.

#include "app/dev_panel.h"
#include "app/effects_window.h"
#include "audio/audio_output.h"
#include "audio/mixer.h"
#include "audio/player.h"
#include "audio/tone_generator.h"
#include "session/app_settings.h"
#include "ui/effect_keys.h"
#include "ui/effect_tabs.h"
#include "ui/fonts.h"
#include "ui/hardware.h"
#include "ui/help_screen.h"
#include "ui/jam_screen.h"
#include "ui/library_screen.h"
#include "ui/mix_screen.h"
#include "ui/nav_bar.h"
#include "ui/notice.h"
#include "ui/now_playing.h"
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
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace {

#ifdef NDEBUG
constexpr bool kGpuChecks = false;
#else
constexpr bool kGpuChecks = true;  // SDL checks every call, and stops the app on a mistake
#endif

int fail(const char* what)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Sinter", (std::string(what) + ": " + SDL_GetError()).c_str(), nullptr);
    return 1;
}

// On every page but the library: how the songs being added come along.
void drawImports(sinter::ui::Hardware& hw, const sinter::library::Library& library)
{
    using sinter::ui::Hardware;
    using State = sinter::library::SongEntry::State;
    const sinter::library::SongEntry* now = nullptr;
    int waiting = 0;
    for (const auto& song : library.songs()) {
        if (song.state == State::Queued) ++waiting;
        else if (song.state == State::Checking || song.state == State::Splitting || song.state == State::Analyzing) now = &song;
    }
    if (now == nullptr) return;
    std::string text = "Adding " + now->title;
    if (waiting > 0) text += " (" + std::to_string(waiting) + " more)";
    const bool splitting = now->state == State::Splitting;
    const std::string part = splitting ? std::to_string(static_cast<int>(now->progress * 100.0)) + "%" : std::string();
    constexpr float kWidth = 400.0f, x = Hardware::kRight - kWidth;
    hw.text({x, 760.0f, kWidth - 60.0f, 24.0f}, text, sinter::ui::TextKind::Plain, 16.0f, hw.theme().text);
    hw.text({Hardware::kRight - 56.0f, 760.0f, 56.0f, 24.0f}, part, sinter::ui::TextKind::Plain, 16.0f, hw.theme().text, Hardware::Align::Right);
    hw.progress({x, 785.0f, kWidth, 6.0f}, now->state == State::Analyzing ? 1.0f : splitting ? static_cast<float>(now->progress) : 0.0f);
}

// Says which songs were just deleted, or could not be. `deleting`: the ones being deleted, last frame.
void sayDeleted(sinter::ui::Notice& notice, const sinter::library::Library& library, std::map<std::int64_t, std::string>& deleting)
{
    for (auto it = deleting.begin(); it != deleting.end();) {
        const auto& songs = library.songs();
        const auto song = std::find_if(songs.begin(), songs.end(), [&](const auto& s) { return s.ticket == it->first; });
        if (song != songs.end() && song->removing) {
            ++it;
            continue;
        }
        notice.say((song == songs.end() ? "Deleted " : "Not deleted: ") + it->second);
        it = deleting.erase(it);
    }
    for (const auto& song : library.songs())
        if (song.removing) deleting.emplace(song.ticket, song.title);
}

// Says which songs have just become ready. `adding`: the ones that were not, last frame.
void sayReady(sinter::ui::Notice& notice, const sinter::library::Library& library, std::set<std::int64_t>& adding)
{
    using State = sinter::library::SongEntry::State;
    for (const auto& song : library.songs()) {
        if (song.state == State::Ready) {
            if (adding.erase(song.ticket) > 0) notice.say("Ready: " + song.title);
        } else if (song.state == State::Failed) {
            if (adding.erase(song.ticket) > 0) notice.say("Could not add " + song.title);
        } else {
            adding.insert(song.ticket);
        }
    }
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
    const auto settingsFile = sinter::library::Library::defaultCacheDir() / "settings.json";
    sinter::session::AppSettings settings = sinter::session::loadSettings(settingsFile);
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) {
        const bool kept = settings.windowWidth > 0;
        SDL_SetWindowSize(window, std::min(kept ? settings.windowWidth : static_cast<int>(1280 * scale), usable.w * (kept ? 10 : 9) / 10),
                          std::min(kept ? settings.windowHeight : static_cast<int>(800 * scale), usable.h * (kept ? 10 : 9) / 10));
    }
    SDL_SetWindowMinimumSize(window, 640, 400);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    if (settings.maximized) SDL_MaximizeWindow(window);
    SDL_ShowWindow(window);

    SDL_GPUDevice* gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, kGpuChecks, nullptr);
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
    panel.effectControls().tabs = sinter::ui::EffectTabs::fromIds(settings.effectTabs);
    panel.setVisualsStatus(visuals->status());

    // Development layout, as the models: the fonts are read from the source tree.
    const auto fontFolder = std::filesystem::path(SINTER_SOURCE_DIR) / "assets" / "fonts";
    const sinter::ui::Fonts fonts(fontFolder);
    // The effect keys can have a window of their own (on another screen).
    sinter::EffectsWindow effectsWindow(gpu, fontFolder);
    panel.effectControls().apart = settings.effectsApart;
    if (settings.effectToggles) panel.effectControls().toggles = sinter::ui::EffectTabs::togglesFromIds(*settings.effectToggles);
    sinter::dsp::HoldEffects::Held heldApart = 0;  // with the mouse, in that window
    enum class Screen { Start, Settings, Jam, Songs, Library, Mix, Visuals, Help, Panel };  // Panel: the debug panel, F12
    Screen screen = Screen::Start;
    Screen beforePanel = Screen::Start;
    bool settingsChanged = false;
    sinter::ui::StartScreen startScreen;
    sinter::ui::JamScreen jamScreen;
    sinter::ui::SongPicker songPicker;
    sinter::ui::LibraryScreen libraryScreen;
    sinter::ui::MixScreen mixScreen;
    sinter::ui::HelpScreen helpScreen;
    sinter::ui::NavBar navBar;
    sinter::ui::Notice notice;
    std::set<std::int64_t> adding;
    std::map<std::int64_t, std::string> deleting;
    bool fullScreen = false;
    sinter::ui::SettingsScreen settingsScreen;
    bool opened = false;  // a project was just opened: without songs, choose them first

    using sinter::ui::Page;
    const auto projectOpen = [&] { return panel.projects().isOpen() || panel.projects().opening(); };
    // The key of the bottom row that is lit on a screen.
    const auto pageOf = [](Screen s) {
        switch (s) {
        case Screen::Settings: return Page::Settings;
        case Screen::Jam: return Page::Jam;
        case Screen::Songs:
        case Screen::Library: return Page::Songs;
        case Screen::Mix: return Page::Mix;
        case Screen::Visuals: return Page::Visuals;
        case Screen::Help: return Page::Help;
        default: return Page::Projects;
        }
    };
    const auto show = [&](Screen next) {
        if (next == screen) return;
        if (screen == Screen::Library) libraryScreen.leave(player);
        if (screen == Screen::Songs) songPicker.leave();
        if (next == Screen::Start) startScreen.show();
        screen = next;
    };
    const auto showPage = [&](Page page) {
        switch (page) {
        case Page::Projects: return show(Screen::Start);
        case Page::Songs: return show(projectOpen() ? Screen::Songs : Screen::Library);  // without a project: all songs
        case Page::Jam: return show(Screen::Jam);
        case Page::Mix: return show(Screen::Mix);
        case Page::Visuals: return show(Screen::Visuals);
        case Page::Settings: return show(Screen::Settings);
        case Page::Help: return show(Screen::Help);
        }
    };

    bool done = false;
    while (!done) {
        SDL_Event event;
        bool dropped = false;
        while (SDL_PollEvent(&event)) {
            if (effectsWindow.handle(event, window)) continue;
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) done = true;
            if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {  // songs dropped on the window
                panel.importFile(event.drop.data);
                dropped = true;
            }
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                done = true;
        }
        if (dropped && screen != Screen::Panel) show(Screen::Library);  // it shows how they come along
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
        panel.mix().setScenesAfterVocal(settings.scenesAfterVocal);
        panel.mix().setVocalBlend(settings.vocalBlendBeats);
        const sinter::session::AppSettings before = settings;
        panel.setSoundDelay(settings.soundDelayMs);
        panel.setHoldKeys(screen == Screen::Jam || screen == Screen::Mix || screen == Screen::Visuals || screen == Screen::Panel);
        panel.setHeldOnScreen((screen == Screen::Mix ? mixScreen.heldEffects() : screen == Screen::Jam ? jamScreen.heldEffects() : 0u) | heldApart);
        panel.mix().setDragging(ImGui::IsMouseDown(ImGuiMouseButton_Left));
        panel.update();
        if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) {
            fullScreen = !fullScreen;
            SDL_SetWindowFullscreen(window, fullScreen);
        }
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
        } else {
            sinter::ui::Hardware hw(fonts, sinter::ui::themeById(settings.theme), sinter::ui::fontSetById(settings.fonts),
                                    settings.textSize);
            const auto& heard = panel.visualInput();
            sinter::ui::NavBar::Context nav{panel.mix(), mixer, settings, notice};
            nav.page = pageOf(screen);
            nav.projectOpen = projectOpen();
            nav.playing = heard.playing;
            nav.typing = screen == Screen::Songs || screen == Screen::Library;
            nav.keepsEsc = (screen == Screen::Start && startScreen.typing()) || (screen == Screen::Songs && songPicker.searching()) ||
                           (screen == Screen::Library && libraryScreen.searching()) || (screen == Screen::Settings && settingsScreen.showsCredits());
            const bool overVisuals = screen == Screen::Visuals;
            Screen next = screen;  // where the page itself leads
            const sinter::ui::Heard nowHeard{heard.playing, heard.beat, heard.beatsPerBar};
            hw.show(sinter::ui::nowPlaying(panel.mix(), nowHeard));
            hw.begin("screen", {.plate = !overVisuals});
            if (screen == Screen::Start) {
                using Action = sinter::ui::StartScreen::Action;
                if (startScreen.draw(hw, panel.projects()) == Action::OpenedProject) {
                    next = Screen::Jam;
                    opened = true;
                }
            } else if (screen == Screen::Jam) {
                using Action = sinter::ui::JamScreen::Action;
                const Action action = jamScreen.draw(
                    hw, {panel.mix(), panel.projects(), mixer, nowHeard, panel.effectControls(), panel.heldEffects(), panel.slotLevels(), notice});
                if (action == Action::Songs || (opened && !panel.projects().opening() && panel.mix().projectSongs().empty())) next = Screen::Songs;
                if (!panel.projects().opening()) opened = false;
            } else if (screen == Screen::Songs) {
                using Action = sinter::ui::SongPicker::Action;
                if (songPicker.draw(hw, panel.mix()) == Action::Library) next = Screen::Library;
            } else if (screen == Screen::Library) {
                using Action = sinter::ui::LibraryScreen::Action;
                const bool exporting = panel.exporter().status().state == sinter::Exporter::State::Running;
                const Action action = libraryScreen.draw(hw, {panel.library(), panel.mix(), player, mixer.playing(), exporting, nav.projectOpen});
                if (action == Action::Import) panel.chooseImports();
                if (action == Action::Choose) next = Screen::Songs;
            } else if (screen == Screen::Help) {
                helpScreen.draw(hw, panel.effectControls().tabs);
            } else if (screen == Screen::Mix) {
                mixScreen.draw(hw, {panel.mix(), mixer, panel.exporter(), settings, panel.effectControls(), panel.heldEffects()});
            } else if (screen == Screen::Settings) {
                settingsScreen.draw(hw, settings);
            } else if (!visuals->available()) {
                hw.text({sinter::ui::Hardware::kLeft, 360.0f, sinter::ui::Hardware::kRight - sinter::ui::Hardware::kLeft, 40.0f}, "Visuals are not available here.",
                        sinter::ui::TextKind::Plain, 24.0f, 0xffffff, sinter::ui::Hardware::Align::Centre);
            }
            const auto pressed = overVisuals ? navBar.drawOnVisuals(hw, nav) : navBar.draw(hw, nav);
            if (pressed.play) libraryScreen.hush(player);  // one thing at a time
            sayReady(notice, panel.library(), adding);
            sayDeleted(notice, panel.library(), deleting);
            if (screen != Screen::Library && !overVisuals) drawImports(hw, panel.library());
            notice.draw(hw);
            hw.end();
            show(next);
            if (pressed.page) showPage(*pressed.page);
        }
        const SDL_WindowFlags shape = SDL_GetWindowFlags(window);
        if ((shape & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED)) == 0) {
            settings.maximized = (shape & SDL_WINDOW_MAXIMIZED) != 0;
            if (!settings.maximized) SDL_GetWindowSize(window, &settings.windowWidth, &settings.windowHeight);
        }
        if (auto& effects = panel.effectControls(); settings.effectTabs != before.effectTabs) {  // put back in Settings
            effects.tabs = sinter::ui::EffectTabs::fromIds(settings.effectTabs);
        } else if (effects.arranged) {  // the families are kept as none, so new effects find theirs
            settings.effectTabs = effects.tabs == sinter::ui::EffectTabs{} ? decltype(settings.effectTabs){} : effects.tabs.ids();
        }
        panel.effectControls().arranged = false;
        if (auto& effects = panel.effectControls(); effects.togglesChanged) {
            settings.effectToggles = sinter::ui::EffectTabs::toggleIds(effects.toggles);
            effects.togglesChanged = false;
        } else if (settings.effectToggles != before.effectToggles) {  // put back in Settings
            effects.toggles = settings.effectToggles ? sinter::ui::EffectTabs::togglesFromIds(*settings.effectToggles)
                                                     : sinter::ui::EffectTabs::defaultToggles();
        }
        {  // the effects' own window opens and closes here
            auto& effects = panel.effectControls();
            if (effectsWindow.closeWanted()) effects.apart = false;
            const sinter::EffectsWindow::Place was{settings.effectsX, settings.effectsY, settings.effectsWidth, settings.effectsHeight};
            if (effects.apart && !effectsWindow.isOpen() && !effectsWindow.open(was)) effects.apart = false;
            if (!effects.apart && effectsWindow.isOpen()) effectsWindow.close();
            if (!effectsWindow.isOpen()) heldApart = 0;
            settings.effectsApart = effects.apart;
            if (const auto now = effectsWindow.place(); now.w > 0) {
                settings.effectsX = now.x;
                settings.effectsY = now.y;
                settings.effectsWidth = now.w;
                settings.effectsHeight = now.h;
            }
        }
        settings.scenesAfterVocal = panel.mix().scenesAfterVocal();  // chosen in the Scenes menu
        settings.vocalBlendBeats = panel.mix().vocalBlend();         // chosen in the Change menu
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
            // Laid out for the size before (the window just changed): leave this one frame empty.
            const bool fits = static_cast<Uint32>(drawData->DisplaySize.x * drawData->FramebufferScale.x + 0.5f) == width &&
                              static_cast<Uint32>(drawData->DisplaySize.y * drawData->FramebufferScale.y + 0.5f) == height;
            ImGui_ImplSDLGPU3_PrepareDrawData(drawData, cmd);
            SDL_GPUColorTargetInfo target = {};
            target.texture = swapchain;
            target.clear_color = SDL_FColor{0.08f, 0.08f, 0.10f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
            if (showVisuals) visuals->draw(cmd, pass, visualState.params());
            if (fits) ImGui_ImplSDLGPU3_RenderDrawData(drawData, cmd, pass);
            SDL_EndGPURenderPass(pass);
        }
        SDL_SubmitGPUCommandBuffer(cmd);

        effectsWindow.frame(sinter::ui::themeById(settings.theme), sinter::ui::fontSetById(settings.fonts), settings.textSize,
                            [&](sinter::ui::Hardware& face) { heldApart = sinter::ui::drawEffectsWindow(face, panel.heldEffects(), panel.effectControls()); });
    }

    audio.close(); // stop the audio thread before the sources are destroyed
    effectsWindow.close();  // before the GPU device goes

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
