// Shuffle: which parts it picks from made-up songs, and dealing them into a real mix.

#include "audio/mixer.h"
#include "audio/player.h"
#include "separation/stem_splitter.h"
#include "session/pad_grid.h"
#include "session/shuffle.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <thread>

using namespace sinter;
using namespace sinter::session;
using library::Library;
using Outcome = Shuffle::Outcome;

namespace {

// A ready song of 32 bars at `bpm`: 8 bars of intro, 16 of verse, 2 of bridge, 6 of outro. Its
// vocals are silent in the intro.
library::SongEntry song(std::int64_t ticket, double bpm, int key)
{
    library::SongEntry s;
    s.ticket = ticket;
    s.state = library::SongEntry::State::Ready;
    s.title = "Song " + std::to_string(ticket);
    const double beat = 60.0 / bpm, bar = 4.0 * beat;
    s.durationSeconds = 32.0 * bar;
    library::BeatRecord beats;
    for (int i = 0; i <= 128; ++i) {
        beats.beats.push_back(i * beat);
        if (i % 4 == 0) beats.downbeats.push_back(i);
    }
    s.beats = beats;
    library::KeyRecord k;
    k.key = key;
    k.confidence = 0.9f;
    s.key = k;
    const auto section = [&](int from, int to, const char* label) {
        library::SongSection x;
        x.startBar = from;
        x.endBar = to;
        x.start = from * bar;
        x.end = to * bar;
        x.label = label;
        s.sections.push_back(x);
    };
    section(0, 8, "intro");
    section(8, 24, "verse");
    section(24, 26, "bridge");
    section(26, 32, "outro");
    for (const char* type : {"vocals", "drums", "bass", "other"}) {
        library::StemRecord stem;
        stem.type = type;
        analysis::FeatureFrames f;
        f.hopSeconds = 0.5;
        const int frames = static_cast<int>(s.durationSeconds / 0.5);
        for (int i = 0; i < frames; ++i)
            for (int b = 0; b < analysis::kFeatureBands; ++b)
                f.power.push_back(std::string_view(type) == "vocals" && i * 0.5 < 8.0 * bar ? 0.0f : 0.1f);
        stem.features = f;
        s.stems.push_back(stem);
    }
    return s;
}

struct SongSet {
    explicit SongSet(int count)
    {
        for (int i = 0; i < count; ++i) all.push_back(song(i + 1, 110.0 + i, (i * 2) % 24));
    }
    std::vector<const library::SongEntry*> list() const
    {
        std::vector<const library::SongEntry*> pointers;
        for (const auto& s : all) pointers.push_back(&s);
        return pointers;
    }
    std::vector<library::SongEntry> all;
};

std::vector<Shuffle::Row> rows()
{
    return {{"vocals", {}, false}, {"drums", {}, false}, {"bass", {}, false}, {"other", {}, false}};
}

}  // namespace

TEST_CASE("shuffle: only sections of some length with the stem in them")
{
    const SongSet songs(1);
    const auto list = songs.list();
    std::set<int> sections;
    for (const auto& p : fittingParts(list, "vocals", *list[0], {})) sections.insert(p.part.section);
    CHECK(sections == std::set<int>{1, 3});  // not the silent intro, not the 2 bars of bridge
    CHECK(fittingParts(list, "drums", *list[0], {}).size() == 3);
    CHECK(fittingParts(list, "piano", *list[0], {}).empty());
}

TEST_CASE("shuffle: a song without sections gives the whole song")
{
    SongSet songs(1);
    songs.all[0].sections.clear();
    const auto list = songs.list();
    const auto found = fittingParts(list, "drums", *list[0], {});
    REQUIRE(found.size() == 1);
    CHECK(found[0].part == library::PartRef{1, 1, -1});
}

TEST_CASE("shuffle: locked rows stay, every other row gets another song each time")
{
    const SongSet songs(12);
    const auto list = songs.list();
    Shuffle shuffle(7);
    auto r = rows();
    r[1] = {"drums", library::PartRef{3, 1, 1}, true};
    for (int round = 0; round < 50; ++round) {
        const auto picked = shuffle.pick(list, *list[0], r);
        REQUIRE(picked.size() == 4);
        CHECK_FALSE(picked[1].has_value());
        for (const size_t i : {size_t{0}, size_t{2}, size_t{3}}) {
            REQUIRE(picked[i].has_value());
            CHECK(list[static_cast<size_t>(picked[i]->ticket - 1)]->stems[static_cast<size_t>(picked[i]->stem)].type == r[i].stem);
            if (r[i].now) CHECK(picked[i]->ticket != r[i].now->ticket);
            r[i].now = picked[i];
        }
    }
}

TEST_CASE("shuffle: two rows of one kind never play the same song")
{
    for (const int count : {2, 3, 8}) {
        const SongSet songs(count);
        const auto list = songs.list();
        Shuffle shuffle(11);
        std::vector<Shuffle::Row> r{{"drums", library::PartRef{1, 1, 1}, false}, {"drums", library::PartRef{2, 1, 1}, false}};
        for (int round = 0; round < 50; ++round) {
            const auto picked = shuffle.pick(list, *list[0], r);
            for (size_t i = 0; i < r.size(); ++i)
                if (picked[i]) r[i].now = picked[i];
            CHECK(r[0].now->ticket != r[1].now->ticket);
        }
    }
}

TEST_CASE("shuffle: with one song it still changes the section")
{
    const SongSet songs(1);
    const auto list = songs.list();
    Shuffle shuffle(1);
    auto r = rows();
    r[1].now = library::PartRef{1, 1, 1};
    for (int i = 0; i < 20; ++i) {
        const auto picked = shuffle.pick(list, *list[0], r);
        REQUIRE(picked[1].has_value());
        CHECK(*picked[1] != *r[1].now);
        r[1].now = picked[1];
    }
}

TEST_CASE("shuffle: goes round the library and prefers what fits")
{
    SongSet songs(12);
    songs.all[11] = song(12, 170.0, 13);  // far from the others in tempo and key
    const auto list = songs.list();
    Shuffle shuffle(3);
    std::map<std::int64_t, int> count;
    auto r = rows();
    for (int i = 0; i < 200; ++i) {
        const auto picked = shuffle.pick(list, *list[0], r);
        ++count[picked[2]->ticket];
        r[2].now = picked[2];
    }
    CHECK(count.size() >= 8);
    CHECK(count[12] < count[2]);
}

TEST_CASE("shuffle: follows songs of a common tempo, not the same one twice")
{
    SongSet songs(9);
    songs.all[0] = song(1, 190.0, 0);
    const auto list = songs.list();
    Shuffle shuffle(5);
    int fast = 0, twice = 0;
    std::int64_t last = 0;
    for (int i = 0; i < 100; ++i) {
        const auto* lead = shuffle.pickLead(list);
        REQUIRE(lead != nullptr);
        fast += lead->ticket == 1;
        twice += lead->ticket == last;
        last = lead->ticket;
    }
    CHECK(fast < 10);
    CHECK(twice < 10);
    CHECK(shuffle.pickLead({}) == nullptr);
}

namespace {

Library::Settings fakeSettings(const std::filesystem::path& cache)
{
    Library::Settings s;
    s.cacheDir = cache;
    s.split = [](const separation::Planar& mix, const std::function<bool(double)>&) {
        separation::Stems stems;
        stems.vocals = stems.drums = stems.bass = stems.other = mix;
        return std::optional<separation::Stems>(std::move(stems));
    };
    s.beats = [](const separation::Planar& channels, double rate) {
        library::BeatRecord r;
        const double seconds = static_cast<double>(channels.at(0).size()) / rate;
        for (double t = 0.0; t < seconds; t += 0.5) {
            if (r.beats.size() % 4 == 0) r.downbeats.push_back(static_cast<std::int32_t>(r.beats.size()));
            r.beats.push_back(t);
        }
        return r;
    };
    s.beatModelVersion = "fake/1";
    s.sections = [](const separation::Planar&, double) {
        return std::vector<library::SectionRecord>{{0.0, 8.0, "verse", {}, 0.0f}, {8.0, 16.0, "chorus", {}, 0.0f}, {16.0, 24.0, "outro", {}, 0.0f}};
    };
    s.sectionModelVersion = "fake/1";
    return s;
}

constexpr int kSongs = 6;

// A library of six songs, the mixer driven by hand.
struct Fixture {
    test::TempDir dir{"shuffle"};
    Mixer mixer;
    Player player;
    Library library{fakeSettings(dir.path() / "cache")};
    MixSession mix{mixer, player, library};
    Shuffle shuffle{1};

    Fixture()
    {
        mixer.prepare(48000.0, 512);
        mix.setClicks(false);
        for (int n = 1; n <= kSongs; ++n) {
            const auto wav = dir.path() / ("song" + std::to_string(n) + ".wav");
            test::writeWav16(wav, 44100, {test::sine(200.0 + 40.0 * n, 44100, 24 * 44100)});
            REQUIRE(library.import(wav.string()));
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (library.busy() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        REQUIRE_FALSE(library.busy());
        library.update();
        mix.update();
        REQUIRE(mix.songs().size() == kSongs);
    }
    void frame()  // 1/60 s of sound, then the mix
    {
        std::vector<float> left(400), right(400);
        float* out[2] = {left.data(), right.data()};
        for (int i = 0; i < 2; ++i) mixer.render(out, 2, 400);
        library.update();
        mix.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));  // the render worker and the loads keep up
    }
    template <class Until>
    bool runUntil(Until until)
    {
        for (int i = 0; i < 2000; ++i) {
            frame();
            if (until()) return true;
        }
        return false;
    }
    void play()
    {
        mix.play();
        REQUIRE(runUntil([&] { return mixer.playing() && mixer.masterBeat() > 0.5; }));
    }
    const library::SongEntry& at(int n) const { return *mix.songs()[static_cast<size_t>(n)]; }
    // What each column plays: song and section, in the order of the slots.
    std::map<std::string, std::vector<library::PartRef>> parts() const
    {
        std::map<std::string, std::vector<library::PartRef>> all;
        for (int s = 0; s < Mixer::kSlots; ++s) {
            const auto& slot = mix.slot(s);
            if (const auto* song = slot.used ? mix.song(slot.ticket) : nullptr)
                all[song->stems[static_cast<size_t>(slot.stem)].type].push_back({slot.ticket, slot.stem, slot.section});
        }
        return all;
    }
    // Runs until nothing is on its way in; the beats at which something was going to be heard.
    std::set<double> landings()
    {
        std::set<double> beats;
        REQUIRE(runUntil([&] {
            bool waiting = mix.sceneWaiting();
            for (int s = 0; s < Mixer::kSlots; ++s)
                for (const double beat : {mixer.pendingSwapBeat(s), mixer.pendingSectionBeat(s)})
                    if (!std::isnan(beat)) {
                        beats.insert(beat);
                        waiting = true;
                    }
            return !waiting;
        }));
        return beats;
    }
};

}  // namespace

TEST_CASE_FIXTURE(Fixture, "shuffle: an empty project gets a part in every column and a song to follow, as one undo step")
{
    CHECK(mix.projectSongs().empty());
    REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
    mix.update();
    CHECK(mix.master() != nullptr);
    const auto now = parts();
    CHECK(now.size() == 4);
    for (const auto& [stem, list] : now) CHECK(list.size() == 1);
    for (const auto* row : padSongs(mix)) {  // only songs that play or lead
        const bool plays = std::any_of(now.begin(), now.end(), [&](const auto& x) { return x.second[0].ticket == row->ticket; });
        CHECK((plays || row->ticket == mix.masterTicket()));
    }
    play();
    CHECK(mix.error().empty());
    mix.stop();
    frame();
    REQUIRE(mix.canUndo());
    mix.undo();
    mix.update();
    CHECK(parts().empty());
    CHECK(mix.projectSongs().empty());
}

TEST_CASE_FIXTURE(Fixture, "shuffle: while playing the new parts land together on one bar line; a locked column stays")
{
    for (int n = 0; n < 4; ++n) REQUIRE(pressPad(mix, at(n), padColumns(mix)[static_cast<size_t>(n)], false) >= 0);
    mix.setGain(columnSlot(mix, "bass"), 0.5f);
    mix.setMute(columnSlot(mix, "other"), true);
    play();
    const auto lead = mix.masterTicket();
    const auto before = parts();
    REQUIRE(shuffle.deal(mix, {"drums"}) == Outcome::Done);
    const auto beats = landings();
    REQUIRE(beats.size() == 1);
    CHECK(std::fmod(*beats.begin(), 4.0) == 0.0);
    CHECK(mixer.masterBeat() >= *beats.begin());
    const auto after = parts();
    CHECK(after.at("drums") == before.at("drums"));
    for (const char* stem : {"vocals", "bass", "other"}) {
        REQUIRE(after.at(stem).size() == 1);
        CHECK(after.at(stem)[0].ticket != before.at(stem)[0].ticket);
    }
    CHECK(mix.slot(columnSlot(mix, "bass")).gain == 0.5f);
    CHECK(mix.slot(columnSlot(mix, "other")).mute);
    CHECK(mix.masterTicket() == lead);  // the tempo does not jump
    for (int n = 0; n < 4; ++n) CHECK(mix.inProject(at(n).hash));  // the user's own songs stay
}

TEST_CASE_FIXTURE(Fixture, "shuffle: again while the last one is loading, nothing is let go before the last one is all there")
{
    pressPad(mix, at(0), "drums", false);
    play();
    for (int round = 0; round < 8; ++round) {
        REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
        frame();  // its parts are being loaded
        REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
        const auto wanted = parts();
        int early = 0;
        std::set<double> beats;
        REQUIRE(runUntil([&] {
            bool loading = false, waiting = mix.sceneWaiting();
            for (int s = 0; s < Mixer::kSlots; ++s) loading = loading || mix.slotLoading(s);
            for (int s = 0; s < Mixer::kSlots; ++s)
                if (const double beat = mixer.pendingSwapBeat(s); !std::isnan(beat)) {
                    beats.insert(beat);
                    waiting = true;
                    early += loading ? 1 : 0;
                }
            return !waiting && !loading;
        }));
        CHECK(early == 0);
        CHECK(beats.size() == 1);
        CHECK(parts() == wanted);
    }
    CHECK(mix.error().empty());
}

TEST_CASE_FIXTURE(Fixture, "shuffle: parts stacked in one column are each replaced, none is taken away")
{
    pressPad(mix, at(0), "drums", false);
    pressPad(mix, at(1), "drums", true);
    pressPad(mix, at(2), "vocals", false);
    for (int i = 0; i < 10; ++i) {
        const auto before = parts();
        REQUIRE(before.at("drums").size() == 2);
        REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
        mix.update();
        const auto now = parts();
        REQUIRE(now.at("drums").size() == 2);
        CHECK(now.at("drums")[0].ticket != now.at("drums")[1].ticket);
        CHECK(now.at("drums")[0].ticket != before.at("drums")[0].ticket);
        CHECK(now.at("drums")[1].ticket != before.at("drums")[1].ticket);
        CHECK(now.at("vocals").size() == 1);
    }
}

TEST_CASE_FIXTURE(Fixture, "shuffle: a locked empty column stays empty; with all locked nothing happens")
{
    pressPad(mix, at(0), "drums", false);
    mix.update();
    REQUIRE(shuffle.deal(mix, {"bass", "vocals"}) == Outcome::Done);
    mix.update();
    CHECK(parts().size() == 2);
    CHECK_FALSE(parts().contains("bass"));
    const auto before = parts();
    CHECK(shuffle.deal(mix, {"vocals", "drums", "bass", "other"}) == Outcome::AllLocked);
    mix.update();
    CHECK(parts() == before);
}

TEST_CASE_FIXTURE(Fixture, "shuffle: songs that came along leave again, unless something needs them or they were chosen by hand")
{
    pressPad(mix, at(0), "drums", false);  // the user's own song leads
    mix.update();
    const auto own = at(0).hash;
    const auto needed = [&](const library::SongEntry& row) {
        for (const auto& [stem, list] : parts())
            for (const auto& part : list)
                if (part.ticket == row.ticket) return true;
        return false;
    };
    for (int i = 0; i < 12; ++i) {
        REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
        mix.update();
        CHECK(mix.inProject(own));
        for (const auto* row : padSongs(mix)) CHECK((row->hash == own || needed(*row)));
    }
    // One is pressed by hand, the others are in a scene: all of them stay.
    std::vector<std::string> kept;
    for (const auto* row : padSongs(mix)) kept.push_back(row->hash);
    REQUIRE(mix.saveScene(0));
    for (int i = 0; i < 6; ++i) REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
    mix.update();
    for (const auto& hash : kept) CHECK(mix.inProject(hash));

    mix.clearScene(0);
    const library::SongEntry* guest = nullptr;
    for (const auto* row : padSongs(mix))
        if (row->hash != own && !guest) guest = row;
    REQUIRE(guest != nullptr);
    const std::string hash = guest->hash;
    if (padSlot(mix, *guest, "vocals") >= 0) pressPad(mix, *guest, "vocals", false);  // off: that is no choice for it
    pressPad(mix, *guest, "vocals", false);
    for (int i = 0; i < 12; ++i) REQUIRE(shuffle.deal(mix, {}) == Outcome::Done);
    mix.update();
    CHECK(mix.inProject(hash));
}
