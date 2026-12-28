#include "ui/jam_screen.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "audio/recorder.h"
#include "library/pad_wave.h"
#include "library/suggestions.h"
#include "session/pad_grid.h"
#include "ui/scene_keys.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <vector>

namespace sinter::ui {

namespace {

using session::PadState;

constexpr int kRows = 6;
constexpr int kWaveBars = 48;
constexpr int kHints = 3;  // how many pads of the column light up as good fits
constexpr int kFewestRows = 4;  // fewer songs than rows: taller pads
constexpr float kRowHeight = 54.0f, kGap = 10.0f;
constexpr float kLeft = Hardware::kLeft, kRight = Hardware::kRight;
constexpr Box kWell{216.0f, 160.0f, 764.0f, kGap + kRows * (kRowHeight + kGap)};  // rows of pads, 6 at the least height
constexpr float kSide = 996.0f;  // the right panel
constexpr float kSideWidth = kRight - kSide, kFader = 164.0f;
constexpr float kKnob = 54.0f;  // the filter knob beside the tone keys
constexpr float kScenesY = 572.0f, kSectionsY = 634.0f, kBottomY = 700.0f, kBottomHeight = 54.0f;

float rowHeight(int songs)
{
    const int rows = std::clamp(songs, kFewestRows, kRows);
    return (kWell.h - kGap) / static_cast<float>(rows) - kGap;
}

std::string capital(std::string_view s)
{
    std::string out(s);
    if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

Hardware::Pad look(PadState s)
{
    switch (s) {
    case PadState::None: return Hardware::Pad::None;
    case PadState::Off: return Hardware::Pad::Off;
    case PadState::Waiting: return Hardware::Pad::Waiting;
    case PadState::On: return Hardware::Pad::On;
    }
    return Hardware::Pad::None;
}

std::string minutes(double seconds)
{
    char text[24];
    std::snprintf(text, sizeof(text), "%d:%02d", static_cast<int>(seconds) / 60, static_cast<int>(seconds) % 60);
    return text;
}

// "125 BPM, A minor": what the mix locks to when this song leads it.
std::string tempoAndKey(const library::SongEntry& song)
{
    if (!song.beats) return "its tempo";
    char text[24];
    std::snprintf(text, sizeof(text), "%.0f BPM", analysis::medianBpm(song.beats->beats));
    return std::string(text) + (song.key ? ", " + analysis::keyName(song.key->key) : "");
}

std::string percent(const library::Suggestion& fit)
{
    return std::to_string(static_cast<int>(fit.score.total * 100.0)) + "%";
}

std::string_view stemType(const session::MixSession& mix, int slot)  // "": plays nothing
{
    const auto* song = slot >= 0 ? mix.song(mix.slot(slot).ticket) : nullptr;
    return song ? std::string_view(song->stems[static_cast<size_t>(mix.slot(slot).stem)].type) : std::string_view();
}

}  // namespace

std::string sectionTitle(const library::SongEntry& song, int section)
{
    const auto& label = song.sections[static_cast<size_t>(section)].label;
    int count = 0, number = 0;
    for (int i = 0; i < static_cast<int>(song.sections.size()); ++i) {
        if (song.sections[static_cast<size_t>(i)].label != label) continue;
        ++count;
        if (i <= section) ++number;
    }
    return capital(label) + (count > 1 ? " " + std::to_string(number) : "");
}

JamScreen::Action JamScreen::draw(Hardware& hw, const Context& c)
{
    auto& [mix, projects, mixer, settings, heard, effects, held, levels, notice] = c;
    Action action = Action::None;
    if (chosen_ >= 0 && !mix.song(mix.slot(chosen_).ticket)) chosen_ = -1;
    for (int s = 0; chosen_ < 0 && s < Mixer::kSlots; ++s)
        if (mix.slot(s).used && mix.song(mix.slot(s).ticket)) chosen_ = s;

    if (mix.solo() >= 0) mix.setSolo(chosen_);  // solo follows the chosen part
    held_ = 0;
    useShortcuts(c);

    hw.logo(kLeft, 44.0f, 40.0f);
    drawScreen(hw, c);
    drawHeaderKeys(hw, c);
    drawPads(hw, c);
    if (suggest_) {
        drawAlsoFits(hw, mix);
    } else {
        drawFaders(hw, c);
        drawTone(hw, mix);
        drawFilterKnob(hw, mix, {kRight - kKnob, 356.0f, kKnob, 58.0f});
        if (c.effects.apart) {
            drawEffectsAway(hw, {kSide, 420.0f, kSideWidth, 160.0f}, c.effects);
        } else {
            held_ = drawEffectKeys(hw, {kSide, 420.0f, kSideWidth - 38.0f, 26.0f}, {kSide, 456.0f, kSideWidth, 164.0f}, 3, 17.0f, c.held, c.effects);
            drawDetachKey(hw, {kRight - 32.0f, 420.0f, 32.0f, 26.0f}, c.effects);
            drawEffectControls(hw, {kSide, 630.0f, kSideWidth, 60.0f}, c.effects);
        }
    }
    drawScenes(hw, c);
    drawSections(hw, c);
    if (const Action pressed = drawTransport(hw, c); pressed != Action::None) action = pressed;
    if (songsWanted_) {
        songsWanted_ = false;
        action = Action::Songs;
    }

    // Where a recording went, once its file is written.
    const auto recording = mixer.recorder().status();
    if (wasRecording_ && !recording.recording && recording.error.empty() && !recording.lastFiles.empty()) {
        const auto name = recording.lastFiles.front().filename().u8string();
        c.notice.say("Saved " + std::string(name.begin(), name.end()));
    }
    wasRecording_ = recording.recording;

    std::string note = mix.error().empty() ? projects.error() : mix.error();
    if (note.empty()) note = recording.error;
    if (note.empty() && recording.recording && recording.droppedFrames > 0) note = "The recording lost some sound: the disk is too slow.";
    for (int s = 0; note.empty() && s < Mixer::kSlots; ++s)
        if (mix.slot(s).used && mix.slot(s).ticket == 0 && !mix.slot(s).wanted.song.hash.empty())
            note = "Not in your library: " + mix.slot(s).wanted.song.title + " (" + mix.slot(s).wanted.stem + ")";
    if (!note.empty() && !hw.tipShown()) hw.text(Hardware::kMessageLine, note, TextKind::Plain, 17.0f, hw.theme().text);
    return action;
}

void JamScreen::drawHeaderKeys(Hardware& hw, const Context& c)
{
    auto& mix = c.mix;
    const bool muted = chosen_ >= 0 && mix.slot(chosen_).mute;
    static constexpr std::array<std::string_view, 5> kLabels{"Mute", "Solo", "Clicks", "Stack", "Suggest"};
    const bool lit[] = {muted, mix.solo() >= 0, mix.clicks(), stack_, suggest_};
    const char* tips[] = {"Mute the part you pressed last (M)", "Hear only the part you pressed last (S)", "The metronome",
                          stack_ ? "On: a pad plays along with the others in its column" : "Off: a pad replaces what its column plays",
                          "Show what would fit in place of the part you pressed last"};
    // The key of the mix, a semitone up or down: two small keys stacked, left of the others.
    const Box up{742.0f, 42.0f, 50.0f, 26.0f}, down{742.0f, 72.0f, 50.0f, 26.0f};
    if (hw.key("key up", up, "Key+", 13.0f, mix.keyShift() > 0 ? Hardware::Key::Main : Hardware::Key::Plain) && mix.master())
        mix.setKeyShift(ImGui::GetIO().KeyCtrl ? 0 : mix.keyShift() + 1);
    hw.tip("The whole mix a semitone higher (Ctrl-click: back to the song's key). Right-click a song's name: the key follows it");
    if (hw.key("key down", down, "Key-", 13.0f, mix.keyShift() < 0 ? Hardware::Key::Main : Hardware::Key::Plain) && mix.master())
        mix.setKeyShift(ImGui::GetIO().KeyCtrl ? 0 : mix.keyShift() - 1);
    hw.tip("The whole mix a semitone lower (Ctrl-click: back to the song's key). Right-click a song's name: the key follows it");
    const float left = 800.0f, gap = 8.0f, w = (kRight - left + gap) / 5.0f - gap;
    const float size = hw.fit(kLabels, TextKind::Plain, 20.0f, w - 14.0f);
    for (int i = 0; i < 5; ++i) {
        ImGui::PushID(i);
        const auto n = static_cast<size_t>(i);
        if (hw.key("mode", {left + static_cast<float>(i) * (w + gap), 42.0f, w, 56.0f}, kLabels[n], size,
                   lit[i] ? Hardware::Key::Main : Hardware::Key::Plain)) {
            switch (i) {
            case 0: toggleMute(mix); break;
            case 1: toggleSolo(mix); break;
            case 2: mix.setClicks(!mix.clicks()); break;
            case 3: stack_ = !stack_; break;
            default: suggest_ = !suggest_; break;
            }
        }
        hw.tip(tips[i]);
        ImGui::PopID();
    }
}

JamScreen::Action JamScreen::drawTransport(Hardware& hw, const Context& c)
{
    Action action = Action::None;
    static constexpr std::array<std::string_view, 3> kLabels{"Projects", "Songs", "Mix"};
    const Action actions[] = {Action::Projects, Action::Songs, Action::Mix};
    const float w = 148.0f, gap = 10.0f;
    const float size = hw.fit(kLabels, TextKind::Plain, 22.0f, w - 14.0f);
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(i);
        if (hw.key("page", {kLeft + static_cast<float>(i) * (w + gap), kBottomY, w, kBottomHeight}, kLabels[static_cast<size_t>(i)], size))
            action = actions[i];
        ImGui::PopID();
    }
    using Icon = Hardware::Icon;
    const Box first{kLeft + 3.0f * (w + gap) + 14.0f, kBottomY, 64.0f, kBottomHeight};
    const auto next = [&](int n) { return Box{first.x + static_cast<float>(n) * 74.0f, first.y, first.w, first.h}; };
    if (hw.iconKey("undo", next(0), Icon::Undo, Hardware::Key::Plain, c.mix.canUndo())) undo(c);
    hw.tip("Undo (Ctrl+Z)");
    if (hw.iconKey("redo", next(1), Icon::Redo, Hardware::Key::Plain, c.mix.canRedo())) redo(c);
    hw.tip("Redo (Ctrl+Y)");
    if (hw.iconKey("help", next(2), Icon::Help) || ImGui::IsKeyPressed(ImGuiKey_F1, false)) action = Action::Help;
    hw.tip("All keys (F1)");

    drawChange(hw, c.mix);
    const bool recording = c.mixer.recorder().status().recording;
    if (hw.iconKey("record", {kSide - 80.0f, kBottomY, 96.0f, kBottomHeight}, recording ? Icon::Stop : Icon::Record,
                   recording ? Hardware::Key::Main : Hardware::Key::Warn))
        toggleRecord(c);
    hw.tip(recording ? "Stop recording (R)" : "Record (R)");
    const Box play{kSide + 26.0f, kBottomY, kRight - kSide - 26.0f, kBottomHeight};
    if (c.mix.loading()) hw.key("play", play, "Loading", 22.0f, Hardware::Key::Dark);
    else if (hw.iconKey("play", play, c.heard.playing ? Icon::Stop : Icon::Play, Hardware::Key::Dark)) togglePlay(c);
    hw.tip(c.heard.playing ? "Stop (Space)" : "Play (Space)");
    return action;
}

void JamScreen::undo(const Context& c)
{
    const bool any = c.mix.canUndo();
    c.mix.undo();
    c.notice.say(any ? "Undone" : "Nothing to undo");
}

void JamScreen::redo(const Context& c)
{
    const bool any = c.mix.canRedo();
    c.mix.redo();
    c.notice.say(any ? "Redone" : "Nothing to redo");
}

void JamScreen::useShortcuts(const Context& c)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyAlt || io.KeySuper) return;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    auto& mix = c.mix;
    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? redo(c) : undo(c);
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) redo(c);
        return;
    }
    if (pressed(ImGuiKey_Space)) togglePlay(c);
    if (pressed(ImGuiKey_M)) toggleMute(mix);
    if (pressed(ImGuiKey_S)) toggleSolo(mix);
    if (pressed(ImGuiKey_R)) toggleRecord(c);
    if (pressed(ImGuiKey_Tab)) c.effects.tab = (c.effects.tab + 1) % EffectTabs::kTabs;
}

void JamScreen::togglePlay(const Context& c)
{
    if (c.heard.playing) c.mix.stop();
    else c.mix.play();
}

void JamScreen::toggleMute(session::MixSession& mix)
{
    if (chosen_ >= 0) mix.setMute(chosen_, !mix.slot(chosen_).mute);
}

void JamScreen::toggleSolo(session::MixSession& mix)
{
    mix.setSolo(mix.solo() >= 0 ? -1 : chosen_);
}

void JamScreen::toggleRecord(const Context& c)
{
    Recorder& recorder = c.mixer.recorder();
    if (recorder.status().recording) {
        recorder.stop();
    } else if (c.mixer.sampleRate() > 0.0) {
        Recorder::Options options;
        options.folder = Recorder::defaultFolder();
        options.format = c.settings.recordFlac ? Recorder::Format::Flac : Recorder::Format::Wav;
        options.stems = c.settings.recordParts;
        recorder.start(options, c.mixer.sampleRate());
    }
}

// A name dragged up or down: a line shows where the song goes, letting go puts it there.
void JamScreen::drawReorder(Hardware& hw, session::MixSession& mix)
{
    if (moving_.empty()) return;
    const auto songs = session::padSongs(mix);
    const float step = rowHeight(static_cast<int>(songs.size())) + kGap, top = kWell.y + kGap * 0.5f;
    const float mouse = (ImGui::GetIO().MousePos.y - hw.at(0.0f, 0.0f).y) / hw.scale();
    const int last = std::min(kRows, static_cast<int>(songs.size()) - firstRow_);
    const int row = std::clamp(static_cast<int>(std::lround((mouse - top) / step)), 0, std::max(0, last));
    hw.well({kLeft, top + static_cast<float>(row) * step - 2.0f, 154.0f, 4.0f});
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    const auto at = static_cast<size_t>(firstRow_ + row);
    mix.moveSong(moving_, at < songs.size() ? songs[at]->hash : std::string());
    moving_.clear();
}

void JamScreen::drawScreen(Hardware& hw, const Context& c) const
{
    auto& [mix, projects, mixer, settings, heard, effects, held, levels, notice] = c;
    const Box b = Hardware::kHeaderScreen;
    std::string part = "Press a pad";
    if (const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr) {
        const auto& slot = mix.slot(chosen_);
        part = song->title + " / " + capital(song->stems[static_cast<size_t>(slot.stem)].type) + " / " +
               (slot.section < 0 ? "Whole song" : sectionTitle(*song, slot.section));
    }
    const auto recording = mixer.recorder().status();
    if (recording.recording) {
        part = recording.seconds == 0.0 ? "Recording: starts with the sound" : "Recording " + minutes(recording.seconds);
    }
    std::string bpm, key;
    if (const auto* lead = mix.master()) {
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f BPM", analysis::medianBpm(lead->beats->beats));
        bpm = text;
        if (const auto now = mix.mixKey()) {
            key = analysis::keyName(*now);
            if (mix.keyShift() != 0) key += (mix.keyShift() > 0 ? " +" : " ") + std::to_string(mix.keyShift());
        }
    }
    hw.screen(b, "", "");
    const Rgb ink = hw.theme().lcdText;
    const float line = (b.h - 24.0f) * 0.5f, left = b.x + 22.0f, y = b.y + 12.0f;
    hw.text({left, y, 300.0f, line}, projects.opening() ? "Opening..." : projects.name(), TextKind::Lcd, 24.0f, ink);
    hw.text({left + 310.0f, y, 116.0f, line}, bpm, TextKind::Lcd, 24.0f, ink, Hardware::Align::Right);
    hw.text({left, y + line, 300.0f, line}, part, TextKind::Lcd, 20.0f, ink);
    hw.text({left + 310.0f, y + line, 116.0f, line}, key, TextKind::Lcd, 20.0f, ink, Hardware::Align::Right);
    if (mix.master()) {  // the key: click it to move the whole mix up a semitone, right-click down
        hw.area("key", {left + 300.0f, y + line, 126.0f, line});
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) mix.setKeyShift(ImGui::GetIO().KeyCtrl ? 0 : mix.keyShift() + 1);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) mix.setKeyShift(mix.keyShift() - 1);
        hw.tip("The key of the mix. Click: a semitone up. Right-click: down. Ctrl-click: back to the song's key");
    }

    const int bar = std::clamp(heard.beatsPerBar, 1, 4);  // room for 4 lights
    const int beat = static_cast<int>(((static_cast<long long>(std::floor(heard.beat)) % bar) + bar) % bar);
    for (int i = 0; i < bar; ++i) hw.led({kLeft + 2.0f + static_cast<float>(i) * 30.0f, 96.0f, 14.0f, 14.0f}, heard.playing && i == beat);
}

// An empty project: the pads to come, and the way to get songs.
void JamScreen::drawEmpty(Hardware& hw, const Context& c)
{
    const auto columns = session::padColumns(c.mix).size();
    const float width = (kWell.w - kGap) / static_cast<float>(columns) - kGap;
    for (int row = 0; row < kRows; ++row)
        for (size_t col = 0; col < columns; ++col)
            hw.pad("", {kWell.x + kGap + static_cast<float>(col) * (width + kGap), kWell.y + kGap + static_cast<float>(row) * (kRowHeight + kGap), width, kRowHeight},
                   Hardware::Pad::None, false);
    const Box b{kWell.x + kWell.w * 0.5f - 200.0f, kWell.y + kWell.h * 0.5f - 80.0f, 400.0f, 160.0f};
    hw.well(b);
    hw.text({b.x + 20.0f, b.y + 20.0f, b.w - 40.0f, 36.0f}, "This project has no songs yet", TextKind::Plain, 22.0f, hw.theme().padText, Hardware::Align::Centre);
    if (hw.key("first", {b.x + 90.0f, b.y + 76.0f, b.w - 180.0f, 60.0f}, "Choose songs", 24.0f, Hardware::Key::Main)) songsWanted_ = true;
}

void JamScreen::drawPads(Hardware& hw, const Context& ctx)
{
    auto& mix = ctx.mix;
    const Theme& t = hw.theme();
    const auto columns = session::padColumns(mix);
    const auto songs = session::padSongs(mix);
    const int count = static_cast<int>(songs.size());
    const float width = (kWell.w - kGap) / static_cast<float>(columns.size()) - kGap;
    const auto columnX = [&](size_t c) { return kWell.x + kGap + static_cast<float>(c) * (width + kGap); };

    // Suggest: the fits of the column the chosen part is in; the best of this project's light up.
    const std::string_view wanted = suggest_ ? stemType(mix, chosen_) : std::string_view();
    std::vector<std::int64_t> hints;
    if (!wanted.empty())
        for (const auto& f : mix.columnFits(chosen_))
            if (std::ssize(hints) < kHints && std::any_of(songs.begin(), songs.end(), [&](const auto* s) { return s->ticket == f.part.ticket; }))
                hints.push_back(f.part.ticket);
    const auto hinted = [&](std::int64_t ticket) { return std::find(hints.begin(), hints.end(), ticket) != hints.end(); };
    for (size_t c = 0; c < columns.size(); ++c)
        hw.text({columnX(c), Hardware::kTop, width, 28.0f}, capital(columns[c]), TextKind::Plain, 22.0f, t.text, Hardware::Align::Centre);
    hw.well(kWell);
    if (songs.empty()) return drawEmpty(hw, ctx);
    const float high = rowHeight(count);
    if (ImGui::IsWindowHovered()) firstRow_ -= static_cast<int>(std::lround(ImGui::GetIO().MouseWheel));
    firstRow_ = std::clamp(firstRow_, 0, std::max(0, count - kRows));
    for (int i = 0; i < kRows && firstRow_ + i < count; ++i) {
        const auto& song = *songs[static_cast<size_t>(firstRow_ + i)];
        const float y = kWell.y + kGap + static_cast<float>(i) * (high + kGap);
        const float middle = y + high * 0.5f;
        static constexpr float kTilts[] = {1.7f, 0.9f, 1.3f, 1.4f, -0.5f, 0.6f};
        ImGui::PushID(static_cast<int>(song.ticket));
        // Over the name: an x takes the song out of the project (undo brings it back).
        const bool over = moving_.empty() && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                          ImGui::IsMouseHoveringRect(hw.at(kLeft, y), hw.at(kWell.x - kGap, y + high));
        bool removed = false;
        if (over) {
            removed = hw.key("remove", {kLeft + 108.0f, middle - 15.0f, 32.0f, 28.0f}, "x", 18.0f);
            hw.tip("Take it out of this project. It stays in your library.");
        }
        // The name: click it to make the mix follow this song's tempo and key.
        if (hw.area("master", {kLeft, y, over ? 104.0f : 154.0f, high}) && moving_.empty() && mix.idle()) mix.setMaster(song.ticket);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && song.key)  // the key alone, also while playing
            mix.setKeyTicket(mix.keyTicket() == song.ticket ? 0 : song.ticket);
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 8.0f)) moving_ = song.hash;
        if (moving_.empty())
            hw.tip(song.title + (mix.masterTicket() == song.ticket ? "\nThe mix follows this song's tempo and key"
                                 : mix.idle()                      ? "\nClick: the mix follows this song's tempo and key"
                                                                   : "\nStop to let the mix follow this song") +
                     (mix.keyTicket() == song.ticket ? "\nThe key follows this song (right-click: not any more)"
                                                     : "\nRight-click: only the key follows this song") + "\nDrag: another row");
        hw.nameLabel({kLeft, middle - 24.0f, over ? 102.0f : 142.0f, 48.0f}, song.title, 20.0f, kTilts[i]);
        hw.led({kLeft + 148.0f, middle - 5.0f, 10.0f, 10.0f}, mix.masterTicket() == song.ticket);
        if (mix.keyTicket() == song.ticket) hw.lamp({kLeft + 148.0f, middle + 9.0f, 10.0f, 10.0f}, hw.theme().lit.face);  // the key's song
        for (size_t c = 0; c < columns.size(); ++c) {
            const int slot = session::padSlot(mix, song, columns[c]);
            const Box box{columnX(c), y, width, high};
            const auto* fit = slot < 0 && columns[c] == wanted ? fitOf(mix, song.ticket) : nullptr;
            const bool hint = fit && hinted(song.ticket);
            Hardware::Pad state = hint ? Hardware::Pad::Hint : look(session::padState(mix, song, columns[c]));
            const bool silent = slot >= 0 && (mix.slot(slot).mute || (mix.solo() >= 0 && mix.solo() != slot));
            if (state == Hardware::Pad::On && silent) state = Hardware::Pad::Muted;
            // A lit pad has its own volume along its lower edge: drag it, double-click for 100%.
            const Box volume{box.x + 10.0f, box.y + box.h - 18.0f, box.w - 20.0f, 14.0f};
            if (slot >= 0) {
                ImGui::PushID(static_cast<int>(c));
                hw.area("volume", {volume.x - 8.0f, volume.y - 2.0f, volume.w + 16.0f, volume.h + 5.0f});  // with the handle at either end
                // Touching the volume chooses the pad too, and it keeps playing.
                if (ImGui::IsItemActivated() || ImGui::IsItemClicked(ImGuiMouseButton_Right)) chosen_ = slot;
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    mix.setGain(slot, 1.0f);
                } else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
                    const float at = (ImGui::GetIO().MousePos.x - hw.at(volume.x, 0.0f).x) / (volume.w * hw.scale());
                    mix.setGain(slot, std::clamp(at, 0.0f, 1.0f) * project::kMaxGain);
                }
                hw.tip("Volume of this part: " + std::to_string(static_cast<int>(std::lround(mix.slot(slot).gain * 100.0f))) + "%. Drag it, double-click: 100%");
                ImGui::PopID();
            }
            const bool pressed = hw.pad(columns[c], box, state, slot >= 0 && slot == chosen_);
            if (!mix.master() && !fit && state != Hardware::Pad::None) hw.tip("This sets the tempo and key: " + tempoAndKey(song));
            else if (slot >= 0) hw.tip("Click: turn it off. Right-click or its volume bar: choose it, it keeps playing");
            bool counting = false;
            if (slot >= 0 && ctx.heard.playing) {  // beats until what was pressed is heard
                double lands = ctx.mixer.pendingSwapBeat(slot);
                if (std::isnan(lands)) lands = ctx.mixer.pendingSectionBeat(slot);
                const int left = std::isnan(lands) ? 0 : static_cast<int>(std::ceil(lands - ctx.heard.beat));
                counting = left > 0;
                if (left > 0) hw.text({box.x, box.y, box.w, box.h - 4.0f}, std::to_string(left), TextKind::Plain, 24.0f, 0xffffff, Hardware::Align::Centre);
            }
            const auto stem = std::find_if(song.stems.begin(), song.stems.end(), [&](const auto& x) { return x.type == columns[c]; });
            if (!fit && !counting && state != Hardware::Pad::Muted && stem != song.stems.end()) {
                const auto heights = library::padWave(*stem, library::playedRange(song, slot >= 0 ? mix.slot(slot).section : -1), kWaveBars);
                const bool landed = slot >= 0 && ctx.heard.playing && ctx.heard.beat >= 0.0;
                const double played = landed ? ctx.mixer.sectionProgress(slot, ctx.heard.beat) : -1.0;
                hw.wave({box.x + 10.0f, box.y + 6.0f, box.w - 20.0f, box.h - 28.0f}, heights, state == Hardware::Pad::On ? hw.litText() : t.padText,
                        static_cast<float>(std::max(0.0, played)));
            }
            if (fit) hw.text({box.x, box.y, box.w, box.h - 4.0f}, percent(*fit), TextKind::Plain, hint ? 22.0f : 17.0f, t.padText, Hardware::Align::Centre);
            if (pressed && hint) {
                mix.setPart(chosen_, library::PartRef(fit->part));  // with the section that fits
            } else if (pressed) {
                // Shift: next to what the column plays. Ctrl: only choose a lit pad.
                if (ImGui::GetIO().KeyCtrl && slot >= 0) chosen_ = slot;
                else if (const int now = session::pressPad(mix, song, columns[c], stack_ || ImGui::GetIO().KeyShift); now >= 0) chosen_ = now;
            }
            if (slot >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) chosen_ = slot;
            if (slot >= 0) hw.strip(volume, mix.slot(slot).gain / project::kMaxGain);
            if (state == Hardware::Pad::Muted)
                hw.text({box.x, box.y, box.w, box.h - 12.0f}, mix.slot(slot).mute ? "Muted" : "", TextKind::Plain, 17.0f, 0xffffff, Hardware::Align::Centre);
        }
        ImGui::PopID();
        if (removed) {  // the list changed: the rest is drawn in the next frame
            const std::string title = song.title;
            if (mix.dropSong(std::string(song.hash))) ctx.notice.say("Removed " + title);
            else ctx.notice.say("Stop first to take this song out");
            break;
        }
    }
    drawReorder(hw, mix);
    if (count > kRows) {
        if (hw.key("up", {kLeft, Hardware::kTop, 72.0f, 26.0f}, "Up", 16.0f)) --firstRow_;
        if (hw.key("down", {kLeft + 80.0f, Hardware::kTop, 72.0f, 26.0f}, "Down", 16.0f)) ++firstRow_;
        firstRow_ = std::clamp(firstRow_, 0, count - kRows);
    }
}

const library::Suggestion* JamScreen::fitOf(session::MixSession& mix, std::int64_t song) const
{
    const auto& fits = mix.columnFits(chosen_);
    const auto it = std::find_if(fits.begin(), fits.end(), [&](const auto& f) { return f.part.ticket == song; });
    return it == fits.end() ? nullptr : &*it;
}

void JamScreen::drawAlsoFits(Hardware& hw, session::MixSession& mix)
{
    const Theme& t = hw.theme();
    const Box well{kSide, kWell.y, kSideWidth, 458.0f};
    hw.text({well.x, Hardware::kTop, well.w, 28.0f}, "Also fits", TextKind::Plain, 22.0f, t.text);
    hw.well(well);
    const auto line = [&](float y, const char* text) {
        hw.text({well.x + 14.0f, well.y + y, well.w - 28.0f, 30.0f}, text, TextKind::Plain, 17.0f, t.padText);
    };
    if (stemType(mix, chosen_).empty() || !mix.master()) {
        line(10.0f, "Press a pad first.");
        return;
    }
    const auto fits = mix.columnFits(chosen_);  // a copy: choosing one changes the list
    int i = 0;
    for (const auto& f : fits) {
        const auto* song = mix.song(f.part.ticket);
        if (i == 5) break;
        if (!song || mix.inProject(song->hash)) continue;
        const bool whole = f.part.section < 0 || f.part.section >= static_cast<int>(song->sections.size());
        const Box b{well.x + 10.0f, well.y + 10.0f + static_cast<float>(i) * 89.0f, well.w - 20.0f, 81.0f};
        ImGui::PushID(i++);
        const bool pressed = hw.pad("fit", b, Hardware::Pad::Off, false);
        ImGui::PopID();
        hw.text({b.x + 12.0f, b.y + 8.0f, b.w - 24.0f, 36.0f}, song->title, TextKind::Plain, 20.0f, t.padText);
        hw.text({b.x + 12.0f, b.y + 42.0f, b.w - 90.0f, 32.0f}, whole ? "Whole song" : sectionTitle(*song, f.part.section), TextKind::Plain, 17.0f,
                t.padText);
        hw.text({b.x + b.w - 78.0f, b.y + 42.0f, 66.0f, 32.0f}, percent(f), TextKind::Plain, 20.0f, t.padText, Hardware::Align::Right);
        if (pressed) {
            mix.addSong(*song);
            mix.setPart(chosen_, f.part);
        }
    }
    if (i == 0) {
        line(10.0f, "All the songs that fit");
        line(38.0f, "are on the pads already.");
    }
}

// How a pad's part comes in while playing, and over how many bars.
void JamScreen::drawChange(Hardware& hw, session::MixSession& mix)
{
    using Change = session::MixSession::Change;
    static constexpr std::array<const char*, 3> kHow{"Cut", "Fade", "Sweep"};
    static constexpr std::array<int, 4> kBars{1, 2, 4, 8};
    auto style = mix.changeStyle();
    const Box key{760.0f, kBottomY, 146.0f, kBottomHeight};
    const std::string label = std::string(kHow[static_cast<size_t>(style.how)]) + ", " + std::to_string(style.bars) + (style.bars == 1 ? " bar" : " bars");
    if (hw.key("change", key, label, 18.0f, style.how != Change::Cut || style.bars > 1 ? Hardware::Key::Main : Hardware::Key::Plain)) hw.openList("change list");
    hw.tip("How a pad comes in while playing: cut, fade or filter sweep, and how many bars");
    constexpr float kLine = 42.0f, kEdge = 12.0f, kWide = 344.0f;
    const int blendAt = style.how == Change::Cut ? 5 : 4;  // under the echo choice, which only Cut has
    const int lines = blendAt + 2;
    const Box list{key.x, kBottomY - static_cast<float>(lines) * kLine - 2.0f * kEdge - 6.0f, kWide, static_cast<float>(lines) * kLine + 2.0f * kEdge};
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

// The DJ filter on the whole mix: lows only to the left, highs only to the right, off in the middle.
void JamScreen::drawFilterKnob(Hardware& hw, session::MixSession& mix, const Box& box)
{
    float position = mix.djFilter();
    if (hw.knob("filter", box, position)) mix.setDjFilter(position);
    hw.tip(position == 0.0f ? "Filter on the whole mix: drag left or down for the lows only, right or up for the highs only"
                            : std::string(position < 0.0f ? "Low-pass " : "High-pass ") + std::to_string(static_cast<int>(std::lround(std::abs(position) * 100.0f))) +
                                  "%. Double-click: off");
    const Rgb ink = hw.theme().text;
    hw.text({box.x - 4.0f, box.y + box.h - 14.0f, 18.0f, 14.0f}, "LP", TextKind::Plain, 11.0f, ink);
    hw.text({box.x + box.w - 14.0f, box.y + box.h - 14.0f, 18.0f, 14.0f}, "HP", TextKind::Plain, 11.0f, ink, Hardware::Align::Right);
}

// Takes the lows, mids or highs out of the whole mix; and the dip on every kick.
void JamScreen::drawTone(Hardware& hw, session::MixSession& mix)
{
    static constexpr std::array<const char*, 4> kNames{"Low", "Mid", "High", "Duck"};
    static constexpr std::array<const char*, 4> kTips{"Take the lows out of the whole mix", "Take the mids out of the whole mix",
                                                      "Take the highs out of the whole mix", "The other parts dip each time the drums hit"};
    const float w = (kSideWidth - kKnob + 8.0f) / 4.0f - 8.0f;  // the filter knob to the right
    for (int i = 0; i < 4; ++i) {
        const auto n = static_cast<size_t>(i);
        const std::uint32_t bit = 1u << n;
        const bool on = i < 3 ? (mix.kills() & bit) != 0 : mix.ducking();
        ImGui::PushID(i);
        if (hw.key("tone", {kSide + static_cast<float>(i) * (w + 8.0f), 366.0f, w, 40.0f}, kNames[n], 16.0f,
                   on ? Hardware::Key::Main : Hardware::Key::Plain)) {
            if (i < 3) mix.setKills(mix.kills() ^ bit);
            else mix.setDucking(!mix.ducking());
        }
        hw.tip(kTips[n]);
        ImGui::PopID();
    }
}

void JamScreen::drawFaders(Hardware& hw, const Context& ctx)
{
    auto& mix = ctx.mix;
    const Theme& t = hw.theme();
    const auto columns = session::padColumns(mix);
    hw.text({kSide, Hardware::kTop, kSideWidth, 28.0f}, "Volume", TextKind::Plain, 22.0f, t.text);
    const float step = kSideWidth / static_cast<float>(columns.size());
    std::vector<std::string> names;
    for (const char* column : columns) names.push_back(capital(std::string_view(column).substr(0, columns.size() > 4 ? 3 : 6)));
    const std::vector<std::string_view> labels(names.begin(), names.end());
    const float size = hw.fit(labels, TextKind::Plain, 17.0f, step - 4.0f);
    for (size_t c = 0; c < columns.size(); ++c) {
        // The column's part; the chosen one if it plays several.
        int s = session::columnSlot(mix, columns[c]);
        if (const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr)
            if (session::padSlot(mix, *song, columns[c]) == chosen_) s = chosen_;
        const float x = kSide + (static_cast<float>(c) + 0.5f) * step;  // the middle of the column
        const float wide = std::min(30.0f, step - 14.0f);
        float gain = s >= 0 ? mix.slot(s).gain : 1.0f;
        ImGui::PushID(static_cast<int>(c));
        if (hw.fader("volume", {x - 4.0f - wide * 0.5f, kWell.y, wide, kFader}, gain, 0.0f, project::kMaxGain, s >= 0)) mix.setGain(s, gain);
        if (s >= 0) hw.tip(std::to_string(static_cast<int>(std::lround(gain * 100.0f))) + "%\nDouble-click: 100%");
        ImGui::PopID();
        hw.meter({x + wide * 0.5f, kWell.y, 6.0f, kFader}, s >= 0 && static_cast<size_t>(s) < ctx.levels.size() && ctx.heard.playing ? ctx.levels[static_cast<size_t>(s)] : 0.0f);
        hw.text({x - step * 0.5f, kWell.y + kFader + 6.0f, step, 24.0f}, names[c], TextKind::Plain, size, t.text, Hardware::Align::Centre);
    }
}

// Press: go there. Shift and press, or an empty one: keep the mix as it is now. Right-click: empty it.
void JamScreen::drawScenes(Hardware& hw, const Context& c)
{
    const SceneClock clock{c.heard.playing, c.heard.beat, c.heard.beatsPerBar};
    drawSceneKeys(hw, {kLeft, kScenesY, 154.0f, 44.0f}, {kWell.x, kScenesY, kWell.w, 44.0f}, c.mix, clock, chosen_, c.notice);
}

// How the parts of the chosen one's column share the room. Several have to play.
void JamScreen::drawTogether(Hardware& hw, session::MixSession& mix, const Box& key)
{
    const std::string stem(stemType(mix, chosen_));
    int count = 0;
    for (int s = 0; s < Mixer::kSlots; ++s) count += mix.slot(s).used && stemType(mix, s) == stem ? 1 : 0;
    project::Sharing now = mix.sharing(stem);
    const bool on = now.split || now.turnBars > 0;
    if (hw.key("together", key, "Together", 19.0f, on ? Hardware::Key::Main : Hardware::Key::Plain)) hw.openList("together list");
    hw.tip("How two or more " + stem + " share the room: split the tone, or take turns");

    constexpr float kLine = 42.0f, kEdge = 12.0f, kWide = 384.0f;
    const Box list{key.x, kSectionsY - 2.0f * kEdge - 4.0f * kLine - 6.0f, kWide, 2.0f * kEdge + 4.0f * kLine};
    if (!hw.beginList("together list", list)) return;
    const auto line = [&](int n) { return list.y + kEdge + static_cast<float>(n) * kLine; };
    const Rgb ink = hw.theme().padText;
    hw.text({list.x + kEdge, line(0), kWide - 2.0f * kEdge, kLine - 8.0f},
            count > 1 ? capital(stem) + ": " + std::to_string(count) + " play together" : "Shift click a second pad in this column first", TextKind::Plain, 18.0f, ink);
    if (hw.pad("split", {list.x + kEdge, line(1), kWide - 2.0f * kEdge, kLine - 8.0f}, now.split ? Hardware::Pad::On : Hardware::Pad::Off, false)) {
        now.split = !now.split;
        mix.setSharing(now);
    }
    hw.text({list.x + kEdge + 12.0f, line(1), kWide - 2.0f * kEdge - 24.0f, kLine - 11.0f}, "Split the tone: only the top song keeps its lows", TextKind::Plain, 16.0f,
            now.split ? hw.litText() : ink);
    hw.text({list.x + kEdge, line(2), kWide - 2.0f * kEdge, kLine - 8.0f}, "Take turns, changing every", TextKind::Plain, 18.0f, ink);
    static constexpr std::pair<int, const char*> kTurns[] = {{0, "Off"}, {1, "1 bar"}, {2, "2 bars"}, {4, "4 bars"}};
    const float w = (kWide - 2.0f * kEdge + 8.0f) / 4.0f - 8.0f;
    for (int i = 0; i < 4; ++i) {
        const auto& [bars, name] = kTurns[i];
        const Box b{list.x + kEdge + static_cast<float>(i) * (w + 8.0f), line(3), w, kLine - 8.0f};
        ImGui::PushID(i);
        if (hw.pad("turns", b, now.turnBars == bars ? Hardware::Pad::On : Hardware::Pad::Off, false)) {
            now.turnBars = bars;
            mix.setSharing(now);
        }
        hw.text({b.x, b.y, b.w, b.h - 3.0f}, name, TextKind::Plain, 17.0f, now.turnBars == bars ? hw.litText() : ink, Hardware::Align::Centre);
        ImGui::PopID();
    }
    hw.endList();
}

void JamScreen::drawSections(Hardware& hw, const Context& c)
{
    auto& mix = c.mix;
    const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr;
    if (!song) {
        const char* hint = !mix.master() ? "The first pad you press sets the tempo and key. Or click a song's name first."
                                         : "Press or right-click a pad to choose its section here";
        if (!mix.songs().empty()) hw.text({kWell.x, kSectionsY, kWell.w, 44.0f}, hint, TextKind::Plain, 18.0f, hw.theme().text);
        return;
    }
    const int count = static_cast<int>(song->sections.size()), now = mix.slot(chosen_).section;
    std::vector<std::string> names{"Whole song"};
    for (int i = 0; i < count; ++i) names.push_back(sectionTitle(*song, i));

    hw.text({kLeft, kSectionsY, 154.0f, 44.0f}, "Section", TextKind::Plain, 22.0f, hw.theme().text);
    const Box key{kWell.x, kSectionsY, 230.0f, 44.0f}, together{key.x + key.w + 10.0f, kSectionsY, 126.0f, 44.0f};
    drawTogether(hw, mix, together);
    if (hw.key("sections", key, names[static_cast<size_t>(std::clamp(now, -1, count - 1) + 1)], 20.0f, now >= 0 ? Hardware::Key::Main : Hardware::Key::Plain))
        hw.openList("section list");
    hw.downArrow(key.x + key.w - 24.0f, key.y + key.h * 0.5f, now >= 0 ? hw.litText() : hw.theme().keyText);
    hw.tip("Choose which section of the song this part plays. All: every part of this song that plays");
    const double part = c.heard.playing ? c.mixer.sectionProgress(chosen_, c.heard.beat) : -1.0;
    const bool landed = std::isnan(c.mixer.pendingSectionBeat(chosen_)) && std::isnan(c.mixer.pendingSwapBeat(chosen_));
    const bool running = landed && part >= 0.0 && c.heard.beat >= 0.0;  // not in the count-in
    // How long it has played, the bar, how long until it starts again.
    const float from = together.x + together.w + 6.0f, to = kWell.x + kWell.w;
    constexpr float kTime = 66.0f;
    hw.progress({from + kTime + 10.0f, kSectionsY + 18.0f, to - from - 2.0f * (kTime + 10.0f), 8.0f}, running ? static_cast<float>(part) : 0.0f);
    if (const auto* lead = mix.master(); running && lead) {
        const double left = std::max(0.0, c.mixer.beatsLeft(chosen_, c.heard.beat) * 60.0 / analysis::medianBpm(lead->beats->beats));
        const double played = part < 1.0 ? left * part / (1.0 - part) : 0.0;
        hw.text({from, kSectionsY, kTime, 44.0f}, minutes(played), TextKind::Plain, 18.0f, hw.theme().text, Hardware::Align::Right);
        hw.text({to - kTime, kSectionsY, kTime, 44.0f}, "-" + minutes(left), TextKind::Plain, 18.0f, hw.theme().text);
    }

    // Upwards from the key, in columns.
    constexpr int kPerColumn = 10;
    // With more than one part of this song playing, "All" moves them all to that section.
    const int parts = mix.partsOf(song->ticket);
    constexpr float kAll = 52.0f;
    const float kWide = parts > 1 ? 250.0f + kAll + 8.0f : 250.0f;
    constexpr float kLine = 42.0f, kEdge = 10.0f;
    const int total = count + 1, across = (total + kPerColumn - 1) / kPerColumn, down = std::min(total, kPerColumn);
    const float high = kEdge + static_cast<float>(down) * kLine;
    if (hw.beginList("section list", {key.x, kSectionsY - high - 6.0f, kEdge + static_cast<float>(across) * kWide, high})) {
        for (int i = 0; i < total; ++i) {
            const float x = key.x + kEdge + static_cast<float>(i / kPerColumn) * kWide, y = kSectionsY - high - 6.0f + kEdge + static_cast<float>(i % kPerColumn) * kLine;
            const Box b{x, y, kWide - kEdge - (parts > 1 ? kAll + 8.0f : 0.0f), kLine - 10.0f};
            ImGui::PushID(i);
            const bool on = i - 1 == now;
            if (hw.pad("section", b, on ? Hardware::Pad::On : Hardware::Pad::Off, false)) {
                mix.setSection(chosen_, i - 1);
                ImGui::CloseCurrentPopup();
            }
            if (parts > 1) {
                if (hw.key("all", {b.x + b.w + 8.0f, y, kAll, kLine - 10.0f}, "All", 16.0f)) {
                    mix.setSongSection(song->ticket, i - 1);
                    ImGui::CloseCurrentPopup();
                }
                hw.tip("All " + std::to_string(parts) + " parts of " + song->title + " play this");
            }
            const Rgb ink = on ? hw.litText() : hw.theme().padText;
            hw.text({b.x + 12.0f, b.y, b.w - 80.0f, b.h - 3.0f}, names[static_cast<size_t>(i)], TextKind::Plain, 18.0f, ink);
            if (i > 0)
                hw.text({b.x + b.w - 68.0f, b.y, 56.0f, b.h - 3.0f}, minutes(song->sections[static_cast<size_t>(i - 1)].start), TextKind::Plain, 16.0f, ink, Hardware::Align::Right);
            ImGui::PopID();
        }
        hw.endList();
    }
}

}  // namespace sinter::ui
