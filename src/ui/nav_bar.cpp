#include "ui/nav_bar.h"

#include "ui/layout.h"

#include <array>
#include <string>
#include <string_view>

namespace sinter::ui {

namespace {

using namespace layout;

// From left to right: the pages, the pages with an icon, undo and redo, the change, record, play.
// The last two end where the pads and the panel beside them do.
constexpr float kPageWidth = 96.0f, kIconWidth = 48.0f, kChangeWidth = 120.0f, kRecordWidth = 72.0f;
constexpr float kIcons = Hardware::kLeft + 4.0f * (kPageWidth + kNear) - kNear + kApart;
constexpr float kUndo = kIcons + 3.0f * (kIconWidth + kNear) - kNear + kApart;
constexpr float kChange = kUndo + 2.0f * (kIconWidth + kNear) - kNear + kApart;
constexpr float kRecord = kChange + kChangeWidth + kApart;
static_assert(kRecord + kRecordWidth == kPadsEnd);
constexpr const char* kNoProject = "Open a project first";
constexpr Box kPlay{kSide, kNav, Hardware::kRight - kSide, kNavHeight};

}  // namespace

NavBar::Pressed NavBar::draw(Hardware& hw, const Context& c)
{
    Pressed pressed;
    useShortcuts(c, pressed);
    drawPages(hw, c, pressed);
    if (hw.iconKey("undo", {kUndo, kNav, kIconWidth, kNavHeight}, Hardware::Icon::Undo, Hardware::Key::Plain, c.mix.canUndo())) undo(c);
    hw.tip("Undo (Ctrl+Z)");
    if (hw.iconKey("redo", {kUndo + kIconWidth + kNear, kNav, kIconWidth, kNavHeight}, Hardware::Icon::Redo, Hardware::Key::Plain, c.mix.canRedo())) redo(c);
    hw.tip("Redo (Ctrl+Y)");
    drawChange(hw, c.mix, c.projectOpen);
    const bool recording = c.mixer.recorder().status().recording;
    if (hw.iconKey("record", {kRecord, kNav, kRecordWidth, kNavHeight}, recording ? Hardware::Icon::Stop : Hardware::Icon::Record,
                   recording ? Hardware::Key::Main : Hardware::Key::Warn, recording || c.projectOpen))
        toggleRecord(c);
    hw.tip(recording ? "Stop recording (R)" : c.projectOpen ? "Record (R)" : kNoProject);
    drawPlay(hw, c, pressed);
    sayRecorded(c);
    listOpen_ = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    return pressed;
}

NavBar::Pressed NavBar::drawOnVisuals(Hardware& hw, const Context& c)
{
    Pressed pressed;
    useShortcuts(c, pressed);
    if (hw.key("home", {Hardware::kLeft, kNav, 220.0f, kNavHeight}, c.projectOpen ? "Back to the pads" : "Back to the projects", 20.0f))
        pressed.page = homePage(c.projectOpen);
    drawPlay(hw, c, pressed);
    sayRecorded(c);
    listOpen_ = false;
    return pressed;
}

void NavBar::drawPages(Hardware& hw, const Context& c, Pressed& pressed)
{
    struct Named {
        Page page;
        std::string_view name;
        const char* tip;
    };
    static constexpr std::array<Named, 4> kNamed{{{Page::Projects, "Projects", "Your projects (Ctrl+1)"},
                                                  {Page::Songs, "Songs", "Your songs, and which ones the project uses (Ctrl+2)"},
                                                  {Page::Jam, "Jam", "The pads (Ctrl+3, or Esc)"},
                                                  {Page::Mix, "Mix", "Export, effects and how the mix plays (Ctrl+4)"}}};
    static constexpr std::array<std::string_view, 4> kNames{kNamed[0].name, kNamed[1].name, kNamed[2].name, kNamed[3].name};
    struct WithIcon {
        Page page;
        Hardware::Icon icon;
        const char* tip;
    };
    static constexpr std::array<WithIcon, 3> kWithIcon{{{Page::Visuals, Hardware::Icon::Visuals, "Visuals, over the whole window"},
                                                        {Page::Settings, Hardware::Icon::Settings, "Settings"},
                                                        {Page::Help, Hardware::Icon::Help, "All keys (F1)"}}};
    const auto look = [&](Page page) { return page == c.page ? Hardware::Key::Main : Hardware::Key::Plain; };
    const float size = hw.fit(kNames, TextKind::Plain, 20.0f, kPageWidth - 14.0f);
    float x = Hardware::kLeft;
    for (const auto& [page, name, tip] : kNamed) {
        const bool live = canOpen(page, c.projectOpen);
        if (hw.key(name.data(), {x, kNav, kPageWidth, kNavHeight}, name, size, look(page), live)) pressed.page = page;
        hw.tip(live ? tip : kNoProject);
        x += kPageWidth + kNear;
    }
    x = kIcons;
    for (const auto& [page, icon, tip] : kWithIcon) {
        if (hw.iconKey(tip, {x, kNav, kIconWidth, kNavHeight}, icon, look(page))) pressed.page = page;
        hw.tip(tip);
        x += kIconWidth + kNear;
    }
}

void NavBar::useShortcuts(const Context& c, Pressed& pressed)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyAlt || io.KeySuper) return;
    const auto down = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    // These also work while a text box has the keyboard.
    if (down(ImGuiKey_F1)) pressed.page = Page::Help;
    if (io.KeyCtrl)
        for (int n = 1; n <= 4; ++n)
            if (const auto page = pageOfNumber(n); down(static_cast<ImGuiKey>(ImGuiKey_0 + n)) && canOpen(*page, c.projectOpen)) pressed.page = page;
    if (down(ImGuiKey_Escape) && !c.keepsEsc && !listOpen_) pressed.page = homePage(c.projectOpen);
    if (io.WantTextInput) return;
    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? redo(c) : undo(c);
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) redo(c);
        return;
    }
    // While the arrow keys choose a key on the page, Space presses that one.
    if (down(ImGuiKey_Space) && !io.NavVisible) togglePlay(c, pressed);
    if (down(ImGuiKey_R) && !c.typing) toggleRecord(c);
}

void NavBar::drawPlay(Hardware& hw, const Context& c, Pressed& pressed)
{
    if (c.mix.loading()) hw.key("play", kPlay, "Loading", 22.0f, Hardware::Key::Dark);
    else if (hw.iconKey("play", kPlay, c.playing ? Hardware::Icon::Stop : Hardware::Icon::Play, Hardware::Key::Dark, c.playing || c.projectOpen))
        togglePlay(c, pressed);
    hw.tip(c.playing ? "Stop (Space)" : c.projectOpen ? "Play (Space)" : kNoProject);
}

void NavBar::togglePlay(const Context& c, Pressed& pressed)
{
    if (c.playing) {
        c.mix.stop();
    } else if (c.projectOpen) {
        c.mix.play();
        pressed.play = true;
    }
}

void NavBar::undo(const Context& c)
{
    const bool any = c.mix.canUndo();
    c.mix.undo();
    c.notice.say(any ? "Undone" : "Nothing to undo");
}

void NavBar::redo(const Context& c)
{
    const bool any = c.mix.canRedo();
    c.mix.redo();
    c.notice.say(any ? "Redone" : "Nothing to redo");
}

void NavBar::toggleRecord(const Context& c)
{
    Recorder& recorder = c.mixer.recorder();
    if (recorder.status().recording) {
        recorder.stop();
    } else if (c.projectOpen && c.mixer.sampleRate() > 0.0) {
        Recorder::Options options;
        options.folder = Recorder::defaultFolder();
        options.format = c.settings.recordFlac ? Recorder::Format::Flac : Recorder::Format::Wav;
        options.stems = c.settings.recordParts;
        recorder.start(options, c.mixer.sampleRate());
    }
}

// Where a recording went, once its file is written.
void NavBar::sayRecorded(const Context& c)
{
    const auto recording = c.mixer.recorder().status();
    if (wasRecording_ && !recording.recording && recording.error.empty() && !recording.lastFiles.empty()) {
        const auto name = recording.lastFiles.front().filename().u8string();
        c.notice.say("Saved " + std::string(name.begin(), name.end()));
    }
    wasRecording_ = recording.recording;
}

// How a pad's part comes in while playing, and over how many bars.
void NavBar::drawChange(Hardware& hw, session::MixSession& mix, bool live)
{
    using Change = session::MixSession::Change;
    static constexpr std::array<const char*, 3> kHow{"Cut", "Fade", "Sweep"};
    static constexpr std::array<int, 4> kBars{1, 2, 4, 8};
    auto style = mix.changeStyle();
    const Box key{kChange, kNav, kChangeWidth, kNavHeight};
    const std::string label = std::string(kHow[static_cast<size_t>(style.how)]) + ", " + std::to_string(style.bars) + (style.bars == 1 ? " bar" : " bars");
    if (hw.key("change", key, label, 18.0f, style.how != Change::Cut || style.bars > 1 ? Hardware::Key::Main : Hardware::Key::Plain, live))
        hw.openList("change list");
    hw.tip(live ? "How a pad comes in while playing: cut, fade or filter sweep, and how many bars" : kNoProject);
    constexpr float kLine = 42.0f, kEdge = 12.0f, kWide = 344.0f;
    const int blendAt = style.how == Change::Cut ? 5 : 4;  // under the echo choice, which only Cut has
    const int lines = blendAt + 2;
    const Box list{key.x, kNav - static_cast<float>(lines) * kLine - 2.0f * kEdge - 6.0f, kWide, static_cast<float>(lines) * kLine + 2.0f * kEdge};
    if (!hw.beginList("change list", list)) return;
    const Rgb ink = hw.theme().padText;
    const auto line = [&](int n) { return list.y + kEdge + static_cast<float>(n) * kLine; };
    const auto row = [&](int at, int count, int i, const std::string& name, bool on) {
        const float w = (kWide - 2.0f * kEdge + 8.0f) / static_cast<float>(count) - 8.0f;
        const Box b{list.x + kEdge + static_cast<float>(i) * (w + 8.0f), line(at), w, kLine - 8.0f};
        ImGui::PushID(at * 10 + i);
        const bool pressed = hw.pad("choice", b, on ? Hardware::Pad::On : Hardware::Pad::Off, false);
        hw.text({b.x, b.y, b.w, b.h - 3.0f}, name, TextKind::Plain, 18.0f, on ? hw.litText() : ink, Hardware::Align::Centre);
        ImGui::PopID();
        return pressed;
    };
    hw.text({list.x + kEdge, line(0), kWide, kLine - 8.0f}, "A pad comes in with a", TextKind::Plain, 18.0f, ink);
    for (int i = 0; i < 3; ++i)
        if (row(1, 3, i, kHow[static_cast<size_t>(i)], static_cast<int>(style.how) == i)) style.how = static_cast<Change>(i);
    hw.text({list.x + kEdge, line(2), kWide, kLine - 8.0f}, style.how == Change::Cut ? "on the next line of" : "that takes", TextKind::Plain, 18.0f, ink);
    for (int i = 0; i < 4; ++i) {
        const int bars = kBars[static_cast<size_t>(i)];
        if (row(3, 4, i, std::to_string(bars) + (bars == 1 ? " bar" : " bars"), style.bars == bars)) style.bars = bars;
    }
    if (style.how == Change::Cut) {  // the old vocal's last word echoes away
        if (row(4, 1, 0, style.echoVocals ? "A vocal cut off echoes out" : "A vocal cut off stops dry", style.echoVocals))
            style.echoVocals = !style.echoVocals;
        hw.tip("On: when one vocal takes another's place, the old one's last word echoes away");
    }
    // A vocal changed for another (a pad, a scene) blends in over some beats, ending on the bar.
    struct Blend {
        const char* name;
        double beats;
    };
    static constexpr std::array<Blend, 4> kBlends{{{"Cut", 0.0}, {"1 beat", 1.0}, {"2 beats", 2.0}, {"1 bar", 4.0}}};
    hw.text({list.x + kEdge, line(blendAt), kWide, kLine - 8.0f}, "A new vocal blends in over", TextKind::Plain, 18.0f, ink);
    for (int i = 0; i < static_cast<int>(kBlends.size()); ++i) {
        const auto& blend = kBlends[static_cast<size_t>(i)];
        if (row(blendAt + 1, static_cast<int>(kBlends.size()), i, blend.name, mix.vocalBlend() == blend.beats)) mix.setVocalBlend(blend.beats);
        hw.tip("The old vocal fades out while the new one fades in, ending on the bar line it lands on");
    }
    mix.setChangeStyle(style);
    hw.endList();
}

}  // namespace sinter::ui
