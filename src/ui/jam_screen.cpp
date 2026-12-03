#include "ui/jam_screen.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "audio/recorder.h"
#include "library/suggestions.h"
#include "session/pad_grid.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <vector>

namespace sinter::ui {

namespace {

using session::PadState;

constexpr int kRows = 7;
constexpr int kHints = 3;  // how many pads of the column light up as good fits
constexpr int kSectionKeys = 3;  // besides "Whole song"
constexpr float kRowHeight = 62.0f, kGap = 10.0f;
constexpr Box kWell{212.0f, 152.0f, 778.0f, 514.0f};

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
    auto& [mix, projects, mixer, settings, heard, held] = c;
    Action action = Action::None;
    if (chosen_ >= 0 && !mix.song(mix.slot(chosen_).ticket)) chosen_ = -1;
    for (int s = 0; chosen_ < 0 && s < Mixer::kSlots; ++s)
        if (mix.slot(s).used && mix.song(mix.slot(s).ticket)) chosen_ = s;

    if (mix.solo() >= 0) mix.setSolo(chosen_);  // solo follows the chosen part
    held_ = 0;
    useShortcuts(c);

    hw.logo(52.0f, 30.0f, 41.0f);
    drawScreen(hw, c);
    const auto lit = [](bool on) { return on ? Hardware::Key::Main : Hardware::Key::Plain; };
    const bool muted = chosen_ >= 0 && mix.slot(chosen_).mute;
    if (hw.key("mute", {864.0f, 38.0f, 72.0f, 56.0f}, muted ? "Muted" : "Mute", 19.0f, lit(muted))) toggleMute(mix);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Mute the part you pressed last (M)");
    if (hw.key("solo", {942.0f, 38.0f, 68.0f, 56.0f}, "Solo", 19.0f, lit(mix.solo() >= 0))) toggleSolo(mix);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Hear only the part you pressed last (S)");
    if (hw.key("clicks", {1016.0f, 38.0f, 72.0f, 56.0f}, "Clicks", 19.0f, lit(mix.clicks()))) mix.setClicks(!mix.clicks());

    // Stack: two vocals (or more) at once.
    if (hw.key("stack", {1094.0f, 38.0f, 68.0f, 56.0f}, "Stack", 19.0f, lit(stack_))) stack_ = !stack_;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", stack_ ? "On: a pad plays along with the others in its column" : "Off: a pad replaces what its column plays");

    if (hw.key("suggest", {1168.0f, 38.0f, 76.0f, 56.0f}, "Suggest", 18.0f, lit(suggest_)))
        suggest_ = !suggest_;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Show what would fit in place of the part you pressed last");

    drawPads(hw, mix);
    if (suggest_) drawAlsoFits(hw, mix);
    else {
        drawFaders(hw, mix);
        hw.text({1010.0f, 436.0f, 234.0f, 26.0f}, "Hold for an effect", TextKind::Plain, 20.0f, hw.theme().text);
        held_ = drawEffectKeys(hw, {1010.0f, 468.0f, 234.0f, 194.0f}, 3, 16.0f, c.held);
    }
    drawSections(hw, mix);

    if (hw.key("projects", {52.0f, 692.0f, 130.0f, 54.0f}, "Projects", 22.0f)) action = Action::Projects;
    if (hw.key("help", {188.0f, 692.0f, 28.0f, 54.0f}, "?", 20.0f) || ImGui::IsKeyPressed(ImGuiKey_F1, false)) action = Action::Help;
    if (hw.key("songs", {890.0f, 692.0f, 76.0f, 54.0f}, "Songs", 19.0f)) action = Action::Songs;
    if (hw.key("mix", {974.0f, 692.0f, 60.0f, 54.0f}, "Mix", 19.0f)) action = Action::Mix;  // export, effects, ...
    drawRecord(hw, c);
    const bool on = heard.playing || mix.loading();
    if (hw.key("play", {1140.0f, 692.0f, 104.0f, 54.0f}, mix.loading() ? "Loading" : on ? "Stop" : "Play", 26.0f, Hardware::Key::Dark)) {
        togglePlay(c);
    }

    std::string note = mix.error().empty() ? projects.error() : mix.error();
    const auto recording = mixer.recorder().status();
    if (note.empty()) note = note_;
    if (note.empty()) note = recording.error;
    if (note.empty() && recording.recording && recording.droppedFrames > 0) note = "The recording lost some sound: the disk is too slow.";
    for (int s = 0; note.empty() && s < Mixer::kSlots; ++s)
        if (mix.slot(s).used && mix.slot(s).ticket == 0 && !mix.slot(s).wanted.song.hash.empty())
            note = "Not in your library: " + mix.slot(s).wanted.song.title + " (" + mix.slot(s).wanted.stem + ")";
    if (!note.empty()) hw.text({222.0f, 756.0f, 1000.0f, 26.0f}, note, TextKind::Plain, 17.0f, hw.theme().text);
    return action;
}

void JamScreen::useShortcuts(const Context& c)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyAlt || io.KeySuper) return;
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    auto& mix = c.mix;
    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? mix.redo() : mix.undo();
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) mix.redo();
        return;
    }
    if (pressed(ImGuiKey_Space)) togglePlay(c);
    if (pressed(ImGuiKey_M)) toggleMute(mix);
    if (pressed(ImGuiKey_S)) toggleSolo(mix);
    if (pressed(ImGuiKey_R)) toggleRecord(c);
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

void JamScreen::drawRecord(Hardware& hw, const Context& c)
{
    const bool on = c.mixer.recorder().status().recording;
    if (hw.key("record", {1042.0f, 692.0f, 90.0f, 54.0f}, on ? "Stop rec" : "Record", 19.0f, on ? Hardware::Key::Main : Hardware::Key::Warn))
        toggleRecord(c);
}

void JamScreen::toggleRecord(const Context& c)
{
    Recorder& recorder = c.mixer.recorder();
    if (recorder.status().recording) {
        recorder.stop();
        savedUntil_ = ImGui::GetTime() + 6.0;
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
    const float step = kRowHeight + kGap, top = kWell.y + kGap * 0.5f;
    const float mouse = (ImGui::GetIO().MousePos.y - hw.at(0.0f, 0.0f).y) / hw.scale();
    const int last = std::min(kRows, static_cast<int>(songs.size()) - firstRow_);
    const int row = std::clamp(static_cast<int>(std::lround((mouse - top) / step)), 0, std::max(0, last));
    hw.well({34.0f, top + static_cast<float>(row) * step - 2.0f, 166.0f, 4.0f});
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    const auto at = static_cast<size_t>(firstRow_ + row);
    mix.moveSong(moving_, at < songs.size() ? songs[at]->hash : std::string());
    moving_.clear();
}

void JamScreen::drawScreen(Hardware& hw, const Context& c) const
{
    auto& [mix, projects, mixer, settings, heard, held] = c;
    const Box b{250.0f, 28.0f, 470.0f, 84.0f};
    std::string part = "Press a pad";
    if (const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr) {
        const auto& slot = mix.slot(chosen_);
        part = song->title + " / " + capital(song->stems[static_cast<size_t>(slot.stem)].type) + " / " +
               (slot.section < 0 ? "Whole song" : sectionTitle(*song, slot.section));
    }
    const auto recording = mixer.recorder().status();
    if (recording.recording) {
        part = recording.seconds == 0.0 ? "Recording: starts with the sound" : "Recording " + minutes(recording.seconds);
    } else if (ImGui::GetTime() < savedUntil_ && recording.error.empty() && !recording.lastFiles.empty()) {
        const auto name = recording.lastFiles.front().filename().u8string();
        part = "Saved " + std::string(name.begin(), name.end());
    }
    std::string bpm, key;
    if (const auto* lead = mix.master()) {
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f BPM", analysis::medianBpm(lead->beats->beats));
        bpm = text;
        if (lead->key) key = analysis::keyName(lead->key->key);
    }
    hw.screen(b, "", "");
    const Rgb ink = hw.theme().lcdText;
    const float line = (b.h - 24.0f) * 0.5f, left = b.x + 22.0f, y = b.y + 12.0f;
    hw.text({left, y, 300.0f, line}, projects.opening() ? "Opening..." : projects.name(), TextKind::Lcd, 24.0f, ink);
    hw.text({left + 310.0f, y, 116.0f, line}, bpm, TextKind::Lcd, 24.0f, ink, Hardware::Align::Right);
    hw.text({left, y + line, 300.0f, line}, part, TextKind::Lcd, 20.0f, ink);
    hw.text({left + 310.0f, y + line, 116.0f, line}, key, TextKind::Lcd, 20.0f, ink, Hardware::Align::Right);

    const int bar = std::clamp(heard.beatsPerBar, 1, 4);  // room for 4 lights
    const int beat = static_cast<int>(((static_cast<long long>(std::floor(heard.beat)) % bar) + bar) % bar);
    for (int i = 0; i < bar; ++i) hw.led({748.0f + static_cast<float>(i) * 30.0f, 62.0f, 16.0f, 16.0f}, heard.playing && i == beat);
}

void JamScreen::drawPads(Hardware& hw, session::MixSession& mix)
{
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
        hw.text({columnX(c), 120.0f, width, 28.0f}, capital(columns[c]), TextKind::Plain, 22.0f, t.text, Hardware::Align::Centre);
    hw.well(kWell);
    if (songs.empty()) {
        hw.text({kWell.x + 30.0f, kWell.y + 20.0f, kWell.w - 60.0f, 40.0f}, "No songs here yet. Press Songs to choose some.", TextKind::Plain,
                22.0f, t.padText);
        return;
    }
    if (ImGui::IsWindowHovered()) firstRow_ -= static_cast<int>(std::lround(ImGui::GetIO().MouseWheel));
    firstRow_ = std::clamp(firstRow_, 0, std::max(0, count - kRows));
    for (int i = 0; i < kRows && firstRow_ + i < count; ++i) {
        const auto& song = *songs[static_cast<size_t>(firstRow_ + i)];
        const float y = kWell.y + kGap + static_cast<float>(i) * (kRowHeight + kGap);
        static constexpr float kTilts[] = {1.7f, 0.9f, 1.3f, 1.4f, -0.5f, 0.6f, -0.4f};
        ImGui::PushID(static_cast<int>(song.ticket));
        // Over the name: an x takes the song out of the project, after a second press.
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                          ImGui::IsMouseHoveringRect(hw.at(34.0f, y), hw.at(200.0f, y + kRowHeight));
        const bool asked = removing_ == song.hash;
        if (asked && !over) removing_.clear();
        bool removed = false;
        if (over) {
            if (hw.key("remove", asked ? Box{34.0f, y + 12.0f, 150.0f, 38.0f} : Box{152.0f, y + 14.0f, 32.0f, 30.0f},
                       asked ? "Remove?" : "x", 18.0f, asked ? Hardware::Key::Warn : Hardware::Key::Plain)) {
                removed = asked;
                removing_ = asked ? std::string() : song.hash;
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("Take it out of this project. It stays in your library.");
        }
        // The name: click it to make the mix follow this song's tempo and key.
        const bool named = !asked && hw.area("master", {34.0f, y, over ? 116.0f : 166.0f, kRowHeight});
        if (named && moving_.empty() && mix.idle()) mix.setMaster(song.ticket);
        if (!asked && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 8.0f)) moving_ = song.hash;
        if (!asked && moving_.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s\n%s\nDrag: another row", song.title.c_str(),
                              mix.masterTicket() == song.ticket ? "The mix follows this song's tempo and key"
                              : mix.idle()                      ? "Click: the mix follows this song's tempo and key"
                                                                : "Stop to let the mix follow this song");
        if (!asked || !over) hw.nameLabel({34.0f, y + 12.0f, over ? 114.0f : 150.0f, 38.0f}, song.title, 22.0f, kTilts[i]);
        hw.led({191.0f, y + 26.0f, 10.0f, 10.0f}, mix.masterTicket() == song.ticket);
        for (size_t c = 0; c < columns.size(); ++c) {
            const int slot = session::padSlot(mix, song, columns[c]);
            const Box box{columnX(c), y, width, kRowHeight};
            const auto* fit = slot < 0 && columns[c] == wanted ? fitOf(mix, song.ticket) : nullptr;
            const bool hint = fit && hinted(song.ticket);
            const bool pressed = hw.pad(columns[c], box, hint ? Hardware::Pad::Hint : look(session::padState(mix, song, columns[c])),
                                        slot >= 0 && slot == chosen_);
            if (fit) hw.text({box.x, box.y, box.w, box.h - 4.0f}, percent(*fit), TextKind::Plain, hint ? 22.0f : 17.0f, t.padText, Hardware::Align::Centre);
            if (pressed && hint) {
                mix.setPart(chosen_, library::PartRef(fit->part));  // with the section that fits
            } else if (pressed) {
                // Shift: next to what the column plays. Ctrl: only choose a lit pad.
                if (ImGui::GetIO().KeyCtrl && slot >= 0) chosen_ = slot;
                else if (const int now = session::pressPad(mix, song, columns[c], stack_ || ImGui::GetIO().KeyShift); now >= 0) chosen_ = now;
            }
            if (slot >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) chosen_ = slot;
        }
        ImGui::PopID();
        if (removed) {  // the list changed: the rest is drawn in the next frame
            note_ = mix.dropSong(song.hash) ? "" : "The mix follows " + song.title + ". Stop it first to take the song out.";
            break;
        }
    }
    drawReorder(hw, mix);
    if (mix.idle()) note_.clear();
    if (count > kRows) {
        if (hw.key("up", {34.0f, 120.0f, 78.0f, 28.0f}, "Up", 16.0f)) --firstRow_;
        if (hw.key("down", {120.0f, 120.0f, 78.0f, 28.0f}, "Down", 16.0f)) ++firstRow_;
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
    const Box well{1006.0f, 152.0f, 238.0f, 514.0f};
    hw.text({well.x, 120.0f, well.w, 28.0f}, "Also fits", TextKind::Plain, 22.0f, t.text);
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
        const Box b{well.x + 10.0f, well.y + 10.0f + static_cast<float>(i) * 100.0f, well.w - 20.0f, 92.0f};
        ImGui::PushID(i++);
        const bool pressed = hw.pad("fit", b, Hardware::Pad::Off, false);
        ImGui::PopID();
        hw.text({b.x + 12.0f, b.y + 8.0f, b.w - 24.0f, 36.0f}, song->title, TextKind::Plain, 20.0f, t.padText);
        hw.text({b.x + 12.0f, b.y + 46.0f, b.w - 90.0f, 32.0f}, whole ? "Whole song" : sectionTitle(*song, f.part.section), TextKind::Plain, 17.0f,
                t.padText);
        hw.text({b.x + b.w - 78.0f, b.y + 46.0f, 66.0f, 32.0f}, percent(f), TextKind::Plain, 20.0f, t.padText, Hardware::Align::Right);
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

void JamScreen::drawFaders(Hardware& hw, session::MixSession& mix)
{
    const Theme& t = hw.theme();
    const auto columns = session::padColumns(mix);
    hw.text({1024.0f, 120.0f, 220.0f, 28.0f}, "Volume", TextKind::Plain, 22.0f, t.text);
    const float step = 220.0f / static_cast<float>(columns.size());
    for (size_t c = 0; c < columns.size(); ++c) {
        // The column's part; the chosen one if it plays several.
        int s = session::columnSlot(mix, columns[c]);
        if (const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr)
            if (session::padSlot(mix, *song, columns[c]) == chosen_) s = chosen_;
        const float x = 1024.0f + static_cast<float>(c) * step;
        float gain = s >= 0 ? mix.slot(s).gain : 1.0f;
        ImGui::PushID(static_cast<int>(c));
        if (hw.fader("volume", {x, 156.0f, 34.0f, 236.0f}, gain, 0.0f, project::kMaxGain, s >= 0)) mix.setGain(s, gain);
        ImGui::PopID();
        const float room = std::min(48.0f, step - 6.0f);
        hw.text({x + 17.0f - room * 0.5f, 400.0f, room, 26.0f}, capital(std::string_view(columns[c]).substr(0, columns.size() > 4 ? 2 : 3)), TextKind::Plain, 18.0f, t.text,
                Hardware::Align::Centre);
    }
}

void JamScreen::drawSections(Hardware& hw, session::MixSession& mix)
{
    const auto* song = chosen_ >= 0 ? mix.song(mix.slot(chosen_).ticket) : nullptr;
    if (!song) return;
    const int count = static_cast<int>(song->sections.size()), now = mix.slot(chosen_).section;
    const int pages = std::max(1, (count + kSectionKeys - 1) / kSectionKeys);
    if (sectionsOf_ != chosen_ || sectionsSong_ != song->ticket) {  // another part: show its section
        sectionsOf_ = chosen_;
        sectionsSong_ = song->ticket;
        sectionPage_ = std::max(now, 0) / kSectionKeys;
    }
    sectionPage_ = std::clamp(sectionPage_, 0, pages - 1);

    const auto sectionKey = [&](const char* id, float x, float w, const std::string& name, int section) {
        hw.led({x + w * 0.5f - 10.0f, 678.0f, 20.0f, 7.0f}, now == section);
        if (hw.key(id, {x, 692.0f, w, 54.0f}, name, 20.0f)) mix.setSection(chosen_, section);
    };
    sectionKey("whole", 222.0f, 130.0f, "Whole song", -1);
    if (pages > 1) {
        if (hw.key("before", {362.0f, 692.0f, 36.0f, 54.0f}, "<", 22.0f) && sectionPage_ > 0) --sectionPage_;
        if (hw.key("after", {836.0f, 692.0f, 36.0f, 54.0f}, ">", 22.0f) && sectionPage_ + 1 < pages) ++sectionPage_;
    }
    for (int i = 0; i < kSectionKeys; ++i) {
        const int section = sectionPage_ * kSectionKeys + i;
        if (section >= count) break;
        ImGui::PushID(i);
        sectionKey("section", 408.0f + static_cast<float>(i) * 142.0f, 132.0f, sectionTitle(*song, section), section);
        ImGui::PopID();
    }
}

}  // namespace sinter::ui
