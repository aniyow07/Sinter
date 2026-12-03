#include "ui/song_picker.h"

#include "analysis/key_detector.h"

#include <cstdio>
#include <vector>

namespace sinter::ui {

namespace {

constexpr Box kWell{52.0f, 200.0f, 1176.0f, 478.0f};

std::string facts(const library::ListedSong& song)
{
    char bpm[16];
    std::snprintf(bpm, sizeof(bpm), "%.0f BPM", song.bpm);
    return std::string(bpm) + (song.key >= 0 ? ", " + analysis::keyName(song.key) : "");
}

}  // namespace

SongPicker::Action SongPicker::draw(Hardware& hw, session::MixSession& mix)
{
    std::vector<library::ListedSong> songs;
    std::vector<const library::SongEntry*> entries;  // nullptr: not in the library any more
    std::vector<std::string> hashes;
    for (const auto* s : mix.songs()) {
        songs.push_back(library::listed(*s));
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
    const bool searched = list_.searching();  // then Esc empties the search, and does not leave
    list_.drawBar(hw, 52.0f, 132.0f, 1176.0f);
    const int picked = static_cast<int>(mix.projectSongs().size());
    hw.logo(52.0f, 44.0f, 40.0f);
    hw.screen({340.0f, 28.0f, 470.0f, 84.0f}, "Choose the songs", picked == 1 ? "1 song chosen" : std::to_string(picked) + " songs chosen");
    if (hw.key("done", {1024.0f, 38.0f, 204.0f, 56.0f}, "Start", 26.0f, Hardware::Key::Main) || (!searched && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        action = Action::Done;
        note_.clear();
    }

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
            hw.text({b.x + 18.0f, b.y, 620.0f, b.h - 4.0f}, songs[i].title, TextKind::Plain, 22.0f, ink);
            hw.text({b.x + b.w - 478.0f, b.y, 460.0f, b.h - 4.0f}, entries[i] ? facts(songs[i]) : "not in your library", TextKind::Plain, 18.0f,
                    ink, Hardware::Align::Right);
            ImGui::PopID();
        });
    if (songs.empty())
        hw.text({kWell.x + 30.0f, kWell.y + 20.0f, kWell.w - 60.0f, 40.0f}, "Your library is empty. Press Add songs.", TextKind::Plain, 22.0f, t.padText);

    if (hw.key("add", {52.0f, 692.0f, 190.0f, 54.0f}, "Add songs", 20.0f)) action = Action::Library;
    if (!note_.empty()) hw.text({262.0f, 692.0f, 900.0f, 54.0f}, note_, TextKind::Plain, 18.0f, t.text);
    return action;
}

}  // namespace sinter::ui
