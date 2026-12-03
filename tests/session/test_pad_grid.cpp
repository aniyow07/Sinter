// The pads: which are lit, what a press does, 4 or 6 columns, and the full "other" of a song
// split in 6.

#include "audio/mixer.h"
#include "audio/player.h"
#include "separation/stem_splitter.h"
#include "session/pad_grid.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace sinter;
using namespace sinter::session;
using library::Library;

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
    s.splitSix = [](const separation::Planar&, const separation::Planar& other, const std::function<bool(double)>&) {
        separation::SixStems six;  // half, a quarter and a quarter
        six.other = six.guitar = six.piano = other;
        for (auto& c : six.other) for (auto& x : c) x *= 0.5f;
        for (auto* p : {&six.guitar, &six.piano}) for (auto& c : *p) for (auto& x : c) x *= 0.25f;
        return std::optional<separation::SixStems>(std::move(six));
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
    return s;
}

struct Fixture {
    test::TempDir dir{"pads"};
    Mixer mixer;
    Player player;
    Library library{fakeSettings(dir.path() / "cache")};
    MixSession mix{mixer, player, library};

    Fixture()
    {
        int n = 0;
        for (const double hz : {440.0, 660.0}) {
            const auto wav = dir.path() / ("song" + std::to_string(++n) + ".wav");
            test::writeWav16(wav, 44100, {test::sine(hz, 44100, 8 * 44100)});
            REQUIRE(library.import(wav.string()));
        }
        wait();
        REQUIRE(mix.songs().size() == 2);
    }
    void wait()
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (library.busy() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        REQUIRE_FALSE(library.busy());
        library.update();
        mix.update();
    }
    const library::SongEntry& song(int i) { return *mix.songs()[static_cast<size_t>(i)]; }
    int press(int i, const char* stem, bool add = false)
    {
        const int s = pressPad(mix, song(i), stem, add);
        mix.update();
        return s;
    }
    PadState state(int i, const char* stem) { return padState(mix, song(i), stem); }
    void splitFirst()
    {
        REQUIRE(library.splitInSix(song(0).ticket));
        wait();
        REQUIRE(song(0).stems.size() == 6);
    }
};

}  // namespace

TEST_CASE_FIXTURE(Fixture, "pads: a press lights it, replaces its column, and a second press turns it off")
{
    CHECK(padColumns(mix).size() == 4);
    CHECK(state(0, "vocals") == PadState::Off);
    CHECK(state(0, "piano") == PadState::None);

    const int vocals = press(0, "vocals");
    REQUIRE(vocals >= 0);
    CHECK(mix.slot(vocals).role == library::stemRole(song(0), 0));
    CHECK(state(0, "vocals") == PadState::On);
    CHECK(mix.masterTicket() == song(0).ticket);  // the first song pressed leads

    mix.setGain(vocals, 0.4f);
    CHECK(press(1, "vocals") == vocals);  // in place of it, at the same volume
    CHECK(state(0, "vocals") == PadState::Off);
    CHECK(state(1, "vocals") == PadState::On);
    CHECK(mix.slot(vocals).gain == 0.4f);
    CHECK(mix.masterTicket() == song(0).ticket);

    CHECK(press(1, "vocals") == -1);
    CHECK(state(1, "vocals") == PadState::Off);
    CHECK_FALSE(mix.anySlotFilled());
}

TEST_CASE_FIXTURE(Fixture, "pads: what fits in place of one is of the same kind, not playing, best first")
{
    const int vocals = press(0, "vocals");
    press(0, "drums");
    const auto fits = mix.columnFits(vocals);
    REQUIRE(fits.size() == 1);  // the other song's vocals, once
    CHECK(fits[0].part.ticket == song(1).ticket);
    CHECK(song(1).stems[static_cast<size_t>(fits[0].part.stem)].type == "vocals");
    mix.setPart(vocals, fits[0].part);
    mix.update();
    CHECK(state(1, "vocals") == PadState::On);
    REQUIRE(mix.columnFits(vocals).size() == 1);
    CHECK(mix.columnFits(vocals)[0].part.ticket == song(0).ticket);
    press(0, "vocals", true);  // plays too now
    CHECK(mix.columnFits(vocals).empty());
    mix.clearSlot(vocals);
    CHECK(mix.columnFits(vocals).empty());
}

TEST_CASE_FIXTURE(Fixture, "pads: added ones play together, up to 8, and a missing song keeps its slot")
{
    press(0, "drums");
    press(1, "drums", true);
    CHECK(state(0, "drums") == PadState::On);
    CHECK(state(1, "drums") == PadState::On);
    for (int i = 0; i < 2; ++i)
        for (const char* stem : {"vocals", "bass", "other"}) CHECK(press(i, stem, true) >= 0);
    CHECK(mix.usedSlots() == Mixer::kSlots);

    const auto saved = mix.capture();
    auto missing = saved;
    missing.slots[0].song = {std::string(64, 'a'), "gone"};
    missing.songs.push_back(missing.slots[0].song);  // a song in use is always one of the project's
    mix.apply(missing);
    mix.update();
    int lit = 0;
    for (int i = 0; i < 2; ++i)
        for (const char* stem : {"vocals", "drums", "bass", "other"}) {
            if (state(i, stem) == PadState::On) ++lit;
            else CHECK(press(i, stem, true) == -1);  // no slot left
        }
    CHECK(lit == 7);
    CHECK(mix.capture() == missing);
}

TEST_CASE_FIXTURE(Fixture, "pads: guitar and piano columns by the setting, or when the mix uses one")
{
    splitFirst();
    CHECK(padColumns(mix).size() == 4);
    mix.setGuitarAndPiano(true);
    CHECK(padColumns(mix).size() == 6);
    CHECK(state(1, "piano") == PadState::None);
    press(0, "piano");
    mix.setGuitarAndPiano(false);
    CHECK(padColumns(mix).size() == 6);  // in use
    press(0, "piano");
    CHECK(padColumns(mix).size() == 4);
}

TEST_CASE_FIXTURE(Fixture, "pads: without the columns a song split in 6 plays its full other")
{
    // Only "other" is a stem of the mix, so an offline render shows which audio was loaded.
    const auto load = [&] {
        auto job = mix.exportJob(1);
        REQUIRE(job.load);
        const Mixer::Setup setup = job.load();
        for (const auto& part : setup.slots)
            if (part) {
                float peak = 0.0f;
                for (const float x : part->channels.at(0)) peak = std::max(peak, std::abs(x * part->gain));
                return peak;
            }
        return 0.0f;
    };
    press(0, "other");
    const float before = load();
    REQUIRE(before > 0.1f);
    splitFirst();
    press(0, "drums");
    press(0, "drums");
    CHECK(load() == doctest::Approx(before).epsilon(0.01));
    mix.setGuitarAndPiano(true);
    CHECK(load() == doctest::Approx(before * 0.5f).epsilon(0.01));
}

TEST_CASE_FIXTURE(Fixture, "pads: a project has its own songs, in the order they were chosen")
{
    CHECK(padSongs(mix).empty());
    mix.addSong(song(1));
    mix.addSong(song(1));
    REQUIRE(padSongs(mix).size() == 1);
    CHECK(padSongs(mix)[0] == &song(1));
    press(0, "vocals");  // used: in the project, whatever screen put it there
    REQUIRE(padSongs(mix).size() == 2);
    CHECK(padSongs(mix)[1] == &song(0));

    const auto saved = mix.capture();
    MixSession again(mixer, player, library);
    again.apply(saved);
    CHECK(again.capture() == saved);

    auto old = saved;  // a file from before projects had songs: those it uses
    old.songs.clear();
    again.apply(old);
    REQUIRE(padSongs(again).size() == 1);
    CHECK(padSongs(again)[0] == &song(0));

    const std::string hash = song(0).hash;
    CHECK(mix.dropSong(hash));  // stopped: its pads go off, and another song may lead
    mix.update();
    CHECK(state(0, "vocals") == PadState::Off);
    CHECK(mix.master() == nullptr);
    CHECK_FALSE(mix.inProject(hash));
    CHECK(mix.inProject(song(1).hash));
    CHECK(mix.songs().size() == 2);  // still in the library
}

TEST_CASE_FIXTURE(Fixture, "pads: the song that leads stays while the mix plays; others can go")
{
    mixer.prepare(44100.0, 512);
    press(0, "drums");
    press(1, "vocals");
    mix.play();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!mixer.playing() && std::chrono::steady_clock::now() < deadline) {
        mix.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(mixer.playing());
    CHECK_FALSE(mix.dropSong(song(0).hash));
    CHECK(mix.master() != nullptr);
    CHECK(state(0, "drums") == PadState::On);
    CHECK(mix.dropSong(song(1).hash));
    mix.update();
    CHECK_FALSE(mix.inProject(song(1).hash));
    CHECK(state(1, "vocals") == PadState::Off);
}

TEST_CASE_FIXTURE(Fixture, "pads: songs move to another row")
{
    mix.addSong(song(0));
    mix.addSong(song(1));
    const std::string a = mix.projectSongs()[0].hash, b = mix.projectSongs()[1].hash;
    mix.moveSong(b, a);
    CHECK(mix.projectSongs()[0].hash == b);
    mix.moveSong(b, "");
    CHECK(mix.projectSongs()[0].hash == a);
    mix.moveSong(a, a);
    CHECK(mix.projectSongs()[0].hash == a);
    CHECK(mix.projectSongs().size() == 2);
}

TEST_CASE_FIXTURE(Fixture, "pads: a part in an empty slot starts at 100%, not at the last one's volume")
{
    const int vocals = press(0, "vocals");
    mix.setGain(vocals, 0.4f);
    press(0, "vocals");  // off
    CHECK(press(1, "vocals") == vocals);
    CHECK(mix.slot(vocals).gain == 1.0f);
}
