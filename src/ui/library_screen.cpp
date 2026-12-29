#include "ui/library_screen.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "library/stem_cache.h"
#include "ui/layout.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <vector>

namespace sinter::ui {

namespace {

using State = library::SongEntry::State;

constexpr float kLeft = Hardware::kLeft, kWide = Hardware::kRight - kLeft;
constexpr float kListY = layout::kTitle + SongListView::kBarHeight + layout::kApart;
constexpr Box kWell{kLeft, kListY, kWide, layout::kContentEnd - kListY};
constexpr float kControls = 68.0f;  // the open song's second line, its text centred on the keys
constexpr float kOpenHeight = SongListView::kRowHeight + 58.0f;
constexpr float kPartX = 76.0f, kPartWidth = 880.0f;  // the stems, or what is open

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string capital(std::string s)
{
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::string percent(const char* what, double part)
{
    char text[48];
    std::snprintf(text, sizeof(text), "%s %.0f%%", what, part * 100.0);
    return text;
}

// Songs are worked on one at a time, and a delete waits for its turn.
bool othersBusy(const library::Library& library)
{
    using State = library::SongEntry::State;
    for (const auto& s : library.songs())
        if (s.splittingSix || s.state == State::Queued || s.state == State::Checking || s.state == State::Splitting || s.state == State::Analyzing)
            return true;
    return false;
}

std::string facts(const library::SongEntry& song, const library::Library& library)
{
    switch (song.state) {
    case State::Queued: return "Waiting";
    case State::Checking: return "Checking";
    case State::Splitting: return percent("Splitting", song.progress);
    case State::Analyzing: return "Finding beats and key";
    case State::Failed: return "Failed: " + song.error;
    case State::Ready: break;
    }
    if (song.removing) return othersBusy(library) ? "Will be deleted after the songs being added" : "Deleting...";
    if (song.splittingSix) return percent("Splitting in 6", song.progress);
    if (!song.removeError.empty()) return "Not deleted: " + song.removeError;
    if (!song.sixError.empty()) return "Split in 6 failed: " + song.sixError;
    if (!song.beats) return "No beats found: " + song.beatError;
    char bpm[24];
    std::snprintf(bpm, sizeof(bpm), "%.0f BPM", analysis::medianBpm(song.beats->beats));
    return std::string(bpm) + (song.key ? ", " + analysis::keyName(song.key->key) : "") +
           (song.sections.empty() && !library.findsSections() ? ", no sections" : "");
}

}  // namespace

void LibraryScreen::hush(Player& player)
{
    player.pause();
    heardSong_ = 0;
    heardStem_ = -1;
    start_ = false;
    note_.clear();
}

void LibraryScreen::leave(Player& player)
{
    hush(player);
    open_ = Open::None;
}

void LibraryScreen::listen(const Context& c, const library::SongEntry& song, int stem)
{
    if (c.player.isLoading()) return;
    if (heardSong_ == song.ticket && heardStem_ == stem) {
        hush(c.player);
        return;
    }
    c.mix.stop();  // one thing at a time
    const auto& record = song.stems[static_cast<size_t>(stem)];
    c.player.load(utf8(c.library.stemPath(record)), record.gain);
    heardSong_ = song.ticket;
    heardStem_ = stem;
    note_ = song.title + " / " + capital(record.type);
    start_ = true;
}

LibraryScreen::Action LibraryScreen::draw(Hardware& hw, const Context& c)
{
    Action action = Action::None;
    const Theme& t = hw.theme();
    if (start_ && !c.player.isLoading()) {
        start_ = false;
        const std::string error = c.player.status().error;
        if (error.empty()) {
            c.player.play();
        } else {
            hush(c.player);
            note_ = error;
        }
    }

    const library::SongEntry* lead = c.mix.lead();
    std::vector<const library::SongEntry*> entries;
    std::vector<library::ListedSong> songs;
    for (const auto& s : c.library.songs()) {
        entries.push_back(&s);
        songs.push_back(library::listed(s, lead));
    }
    const int count = static_cast<int>(songs.size());
    list_.drawBar(hw, kLeft, layout::kTitle, kWide, lead != nullptr);
    hw.header(count == 1 ? "1 song" : std::to_string(count) + " songs",
              note_.empty() ? "Press a song to open it" : note_);
    constexpr float kKey = 180.0f;
    const Box add{Hardware::kHeaderKeysEnd - kKey, Hardware::kHeaderKey, kKey, Hardware::kHeaderKeyHeight};
    if (hw.key("import", add, "Add songs", 20.0f)) action = Action::Import;
    if (c.projectOpen) {
        if (hw.key("choose", {add.x - layout::kNear - kKey, add.y, kKey, add.h}, "Choose songs", 20.0f, Hardware::Key::Main)) action = Action::Choose;
        hw.tip("Which of these songs the open project uses");
    }

    const auto now = static_cast<std::int64_t>(std::time(nullptr));
    list_.drawList(
        hw, kWell, songs, [&](size_t i) { return entries[i]->ticket == song_ ? kOpenHeight : SongListView::kRowHeight; },
        [&](size_t i, const Box& b) {
            ImGui::PushID(static_cast<int>(entries[i]->ticket));
            drawRow(hw, c, *entries[i], b, now);
            SongListView::fitLamp(hw, {b.x + 578.0f, b.y + SongListView::kRowHeight * 0.5f - 8.0f, 12.0f, 12.0f}, songs[i].fit);
            ImGui::PopID();
        });
    if (songs.empty())
        hw.text({kWell.x + 30.0f, kWell.y + 20.0f, 1100.0f, 40.0f}, "No songs yet. Press Add songs to choose music files.", TextKind::Plain,
                22.0f, t.padText);
    return action;
}

void LibraryScreen::drawRow(Hardware& hw, const Context& c, const library::SongEntry& song, const Box& b, std::int64_t now)
{
    const Theme& t = hw.theme();
    const bool opened = song.ticket == song_;
    const std::string info = facts(song, c.library);
    hw.row(b);
    if (hw.area("open", {b.x, b.y, b.w, SongListView::kRowHeight})) {
        song_ = opened ? 0 : song.ticket;
        open_ = Open::None;
    }
    const bool noSections = song.state == State::Ready && song.sections.empty() && !c.library.findsSections();
    hw.tip(noSections ? "Verses and choruses need the Sections model: run Sinter's setup again to get it" : info + "\n" + song.path);
    const float h = SongListView::kRowHeight - 2.0f;
    hw.text({b.x + 18.0f, b.y, 540.0f, h}, song.title, TextKind::Plain, 22.0f, opened ? t.lit.top : t.padText);
    hw.text({b.x + 596.0f, b.y, b.w - 596.0f - 150.0f, h}, info, TextKind::Plain, 18.0f, t.padText);
    hw.text({b.x + b.w - 138.0f, b.y, 120.0f, h}, library::addedText(song.addedAt, now), TextKind::Plain, 18.0f, t.padText, Hardware::Align::Right);
    if (!opened) return;

    const float y = b.y + SongListView::kRowHeight - 10.0f, right = b.x + b.w;
    if (open_ == Open::Fix) drawFix(hw, c, song, y);
    else if (open_ != Open::None) drawMore(hw, c, song, y);
    else if (song.state == State::Ready) drawStems(hw, c, song, y);
    if (open_ != Open::None) {
        if (hw.key("close", {right - 146.0f, y + 12.0f, 128.0f, 44.0f}, open_ == Open::Delete ? "Cancel" : "Done", 18.0f)) open_ = Open::None;
        return;
    }
    if (song.state == State::Ready && song.beats && hw.key("fix", {right - 218.0f, y + 12.0f, 96.0f, 44.0f}, "Fix", 18.0f)) open_ = Open::Fix;
    if (!song.removing && hw.key("more", {right - 114.0f, y + 12.0f, 96.0f, 44.0f}, "More", 18.0f)) open_ = Open::More;
}

void LibraryScreen::drawStems(Hardware& hw, const Context& c, const library::SongEntry& song, float y)
{
    const float step = kPartWidth / static_cast<float>(std::max<size_t>(song.stems.size(), 4));
    for (int i = 0; i < static_cast<int>(song.stems.size()); ++i) {
        ImGui::PushID(i);
        const bool on = heardSong_ == song.ticket && heardStem_ == i;
        if (hw.key("stem", {kPartX + static_cast<float>(i) * step, y + 12.0f, step - 8.0f, 44.0f},
                   capital(song.stems[static_cast<size_t>(i)].type), 17.0f, on ? Hardware::Key::Main : Hardware::Key::Dark))
            listen(c, song, i);
        ImGui::PopID();
    }
}

void LibraryScreen::drawFix(Hardware& hw, const Context& c, const library::SongEntry& song, float y)
{
    library::Overrides o = song.overrides;
    const auto key = [&](const char* id, float x, float w, const char* label, const char* help) {
        const bool pressed = hw.key(id, {kPartX + x, y + 12.0f, w, 44.0f}, label, 16.0f);
        hw.tip(help);
        return pressed;
    };
    if (key("one-", 0.0f, 58.0f, "< 1", "Beat 1 one beat earlier")) --o.beatOneShift;
    if (key("one+", 66.0f, 58.0f, "1 >", "Beat 1 one beat later")) ++o.beatOneShift;
    if (key("half", 136.0f, 62.0f, "Half", "Half the tempo")) o.tempoScale = std::max(o.tempoScale - 1, -1);
    if (key("double", 206.0f, 74.0f, "Double", "Double the tempo")) o.tempoScale = std::min(o.tempoScale + 1, 1);
    if (song.key) {
        const int now = song.key->key;
        if (key("key-", 292.0f, 44.0f, "<", "The key before this one")) o.key = (now + 23) % 24;
        hw.text({kPartX + 340.0f, y, 88.0f, kControls}, analysis::keyName(now), TextKind::Plain, 16.0f, hw.theme().padText,
                Hardware::Align::Centre);
        if (key("key+", 432.0f, 44.0f, ">", "The key after this one")) o.key = (now + 1) % 24;
    }
    if (!song.overrides.empty() && key("reset", 484.0f, 66.0f, "Reset", "Undo all fixes of this song, also its sections and roles")) o = {};
    if (o != song.overrides) c.library.setOverrides(song.ticket, o);
}

void LibraryScreen::drawMore(Hardware& hw, const Context& c, const library::SongEntry& song, float y)
{
    const Theme& t = hw.theme();
    if (open_ == Open::Delete) {
        // The master gives a playing mix its tempo and key; loads and exports read stem files.
        const char* why = !c.library.canRemove(song)                             ? "This song is still being worked on."
                          : song.ticket == c.mix.masterTicket() && c.playing     ? "The mix follows this song: stop it first."
                          : c.mix.loading() || c.exporting                       ? "Wait until the mix or the export is done."
                                                                                 : nullptr;
        hw.text({kPartX, y + 8.0f, 410.0f, 26.0f}, why ? why : "Delete its stems and your fixes? No undo.", TextKind::Plain, 16.0f, t.padText);
        hw.text({kPartX, y + 32.0f, 410.0f, 26.0f}, "Your music file stays where it is.", TextKind::Plain, 16.0f, t.padText);
        if (!why && hw.key("delete", {kPartX + 424.0f, y + 12.0f, 130.0f, 44.0f}, "Delete", 18.0f, Hardware::Key::Warn)) {
            if (heardSong_ == song.ticket) hush(c.player);
            if (c.library.remove(song.ticket)) c.mix.songRemoved(song.ticket);
            open_ = Open::None;
        }
        return;
    }
    if (c.library.canSplitInSix(song)) {
        if (hw.key("six", {kPartX, y + 12.0f, 160.0f, 44.0f}, "Split in 6", 18.0f)) c.library.splitInSix(song.ticket);
        hw.tip("Also take guitar and piano out of \"other\" (about a minute on the GPU)");
    } else {
        hw.text({kPartX, y, 160.0f, kControls}, library::hasSixStems(song.stems) ? "Already in 6" : "", TextKind::Plain, 18.0f,
                t.padText);
    }
    if (hw.key("remove", {kPartX + 176.0f, y + 12.0f, 150.0f, 44.0f}, "Delete...", 18.0f, Hardware::Key::Warn)) open_ = Open::Delete;
}

}  // namespace sinter::ui
