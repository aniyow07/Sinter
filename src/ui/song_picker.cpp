#include "ui/song_picker.h"

#include "analysis/key_detector.h"
#include "ui/layout.h"

#include <cstdio>
#include <utility>
#include <vector>

namespace sinter::ui {

namespace {

using namespace layout;

constexpr float kLeft = Hardware::kLeft, kWide = Hardware::kRight - kLeft;
constexpr float kRow = 44.0f, kRowY = kContentEnd - kKeyEdge - kRow;  // under the list
constexpr float kListY = kTitle + SongListView::kBarHeight + kApart;
constexpr Box kWell{kLeft, kListY, kWide, kRowY - kApart - kListY};

std::string facts(const library::ListedSong& song)
{
    char bpm[16];
    std::snprintf(bpm, sizeof(bpm), "%.0f BPM", song.bpm);
    return std::string(bpm) + (song.key >= 0 ? ", " + analysis::keyName(song.key) : "");
}

}  // namespace

SongPicker::Action SongPicker::draw(Hardware& hw, session::MixSession& mix)
{
    // The lights: how well a song goes with the one the mix follows.
    const library::SongEntry* lead = mix.lead();
    std::vector<library::ListedSong> songs;
    std::vector<const library::SongEntry*> entries;  // nullptr: not in the library any more
    std::vector<std::string> hashes;
    for (const auto* s : mix.songs()) {
        songs.push_back(library::listed(*s, lead));
        entries.push_back(s);
        hashes.push_back(s->hash);
    }
    for (const auto& s : mix.projectSongs()) {
        if (mix.songByHash(s.hash)) continue;
        library::ListedSong missing;
        missing.title = s.title;
        songs.push_back(missing);
        entries.push_back(nullptr);
        hashes.push_back(s.hash);
    }

    const Theme& t = hw.theme();
    Action action = Action::None;
    list_.drawBar(hw, kLeft, kTitle, kWide, lead != nullptr);
    const int picked = static_cast<int>(mix.projectSongs().size());
    hw.header("Choose the songs", picked == 1 ? "1 song chosen" : std::to_string(picked) + " songs chosen");

    list_.drawList(
        hw, kWell, songs, [](size_t) { return SongListView::kRowHeight; },
        [&](size_t i, const Box& b) {
            const bool on = mix.inProject(hashes[i]);
            const Rgb ink = on ? hw.litText() : t.padText;
            ImGui::PushID(hashes[i].c_str());
            if (hw.pad("song", b, on ? Hardware::Pad::On : Hardware::Pad::Off, false)) {
                note_.clear();
                if (!on && entries[i]) mix.addSong(*entries[i]);
                else if (on && !mix.dropSong(hashes[i])) note_ = "The mix follows this song. Stop it first to take the song out.";
            }
            hw.text({b.x + 44.0f, b.y, 594.0f, b.h - 4.0f}, songs[i].title, TextKind::Plain, 22.0f, ink);
            hw.text({b.x + b.w - 478.0f, b.y, 460.0f, b.h - 4.0f}, entries[i] ? facts(songs[i]) : "not in your library", TextKind::Plain, 18.0f,
                    ink, Hardware::Align::Right);
            SongListView::fitLamp(hw, {b.x + 18.0f, b.y + b.h * 0.5f - 8.0f, 12.0f, 12.0f}, songs[i].fit);
            ImGui::PopID();
        });
    constexpr float kAdd = 190.0f, kBeside = kLeft + kAdd + kApart;
    if (hw.key("add", {kLeft, kRowY, kAdd, kRow}, "Add songs", 20.0f)) action = Action::Library;
    if (!note_.empty()) {
        hw.text({kBeside, kRowY, Hardware::kRight - kBeside, kRow}, note_, TextKind::Plain, 18.0f, t.text);
    } else if (lead) {
        static constexpr std::pair<Rgb, const char*> kFits[] = {{kFitGood, "Fits well"}, {kFitFair, "Okay"}, {kFitPoor, "Hard to fit"}};
        constexpr float kSize = 17.0f, kLamp = 12.0f;
        float x = kBeside;
        for (const auto& [colour, name] : kFits) {
            const float width = hw.textWidth(name, TextKind::Plain, kSize) + 1.0f;  // drawn at whole pixels
            hw.lamp({x + 2.0f, kRowY + (kRow - kLamp) * 0.5f, kLamp, kLamp}, colour);
            x += kLamp + 4.0f + kNear;
            hw.text({x, kRowY, width, kRow}, name, TextKind::Plain, kSize, t.text);
            x += width + kApart;
        }
        hw.text({x, kRowY, Hardware::kRight - x, kRow}, "with " + lead->title, TextKind::Plain, 17.0f, t.text);
    }
    if (songs.empty())
        hw.text({kWell.x + 30.0f, kWell.y + 20.0f, kWell.w - 60.0f, 40.0f}, "Your library is empty. Press Add songs.", TextKind::Plain, 22.0f, t.padText);

    return action;
}

}  // namespace sinter::ui
