// The mix being made and the open project, with a fake splitter and beat tracker.

#include "audio/mixer.h"
#include "audio/player.h"
#include "session/mix_session.h"
#include "session/project_session.h"
#include "separation/stem_splitter.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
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
        return std::vector<library::SectionRecord>{{0.0, 4.0, "verse", std::nullopt, 0.0f}, {4.0, 8.0, "chorus", std::nullopt, 0.0f}};
    };
    s.sectionModelVersion = "fake/1";
    return s;
}

void waitIdle(Library& library)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (library.busy() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE_FALSE(library.busy());
    library.update();
}

struct Fixture {
    test::TempDir dir{"session"};
    std::filesystem::path wav = dir.path() / "song.wav";
    Mixer mixer;
    Player player;
    Library library{fakeSettings(dir.path() / "cache")};
    MixSession mix{mixer, player, library};
    ProjectSession projects{project::ProjectStore(dir.path() / "projects"), mix};

    Fixture()
    {
        test::writeWav16(wav, 44100, {test::sine(440, 44100, 8 * 44100)});
        import();
    }
    void import()
    {
        REQUIRE(library.import(wav.string()));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        REQUIRE(library.songs()[0].beats);
    }
    void frame(double now)
    {
        library.update();
        projects.update(now);
        mix.update();
    }
    void setUpMix()
    {
        mix.setMaster(library.songs()[0].ticket);
        mix.setSong(0, library.songs()[0].ticket);
        mix.setStem(0, 2);
        mix.setSection(0, 1);
        mix.setGain(0, 0.5f);
        mix.setMute(1, true);
        mix.setPhraseBars(8);
        mix.setClicks(false);
        frame(0.0);
    }
};

}  // namespace

TEST_CASE_FIXTURE(Fixture, "mix: a saved mix comes back, and so does the rest of its settings")
{
    setUpMix();
    REQUIRE(library.songs()[0].sections.size() == 2);
    const auto saved = mix.capture();
    CHECK(saved.slots.size() == 4);
    CHECK(saved.slots[0].song.hash.size() == 64);

    MixSession again(mixer, player, library);
    again.apply(saved);
    CHECK(again.capture() == saved);
    REQUIRE(again.master() != nullptr);
    CHECK(again.slot(0).stem == 2);
    CHECK(again.slot(0).section == 1);
    CHECK(again.slot(0).gain == 0.5f);
    CHECK(again.slot(1).mute);
    CHECK(again.phraseBars() == 8);
    CHECK_FALSE(again.clicks());
}

TEST_CASE_FIXTURE(Fixture, "mix: a deleted song is missing, and comes back when imported again")
{
    setUpMix();
    const auto saved = mix.capture();
    const auto ticket = library.songs()[0].ticket;
    REQUIRE(library.remove(ticket));
    mix.songRemoved(ticket);
    waitIdle(library);
    frame(1.0);
    REQUIRE(library.songs().empty());
    CHECK(mix.slot(0).ticket == 0);
    CHECK(mix.master() == nullptr);
    CHECK(mix.capture() == saved);  // still named, with stem and section

    import();
    frame(2.0);
    CHECK(mix.master() != nullptr);
    CHECK(mix.slot(0).ticket == library.songs()[0].ticket);
    CHECK(mix.slot(0).stem == 2);
    CHECK(mix.slot(0).section == 1);

    mix.clearSlot(0);  // emptied by hand: not missing, does not come back
    frame(3.0);
    CHECK(mix.slot(0).ticket == 0);
    CHECK(mix.capture().slots[0].song.hash.empty());
}

TEST_CASE_FIXTURE(Fixture, "mix: at most 8 slots, and a removed one is free again")
{
    for (int i = 0; i < 10; ++i) mix.addSlot(library::Role::Lead);
    CHECK(mix.usedSlots() == Mixer::kSlots);
    mix.setGain(3, 0.2f);
    mix.removeSlot(3);
    CHECK(mix.usedSlots() == Mixer::kSlots - 1);
    mix.addSlot(library::Role::Groove);
    CHECK(mix.slot(3).used);
    CHECK(mix.slot(3).gain == 1.0f);
}

TEST_CASE_FIXTURE(Fixture, "project: autosaves after a second, switches, and keeps each mix")
{
    setUpMix();
    projects.createFromMix();
    REQUIRE_MESSAGE(projects.isOpen(), projects.error());
    const auto first = projects.file();
    projects.rename("First");
    const auto file = projects.file();
    CHECK(file != first);

    frame(10.0);
    mix.setGain(0, 0.25f);
    frame(10.1);
    frame(10.9);
    CHECK_FALSE(projects.saved());  // still being changed
    frame(11.2);
    CHECK(projects.saved());

    mix.setGain(0, 0.75f);  // not autosaved yet: opening another project saves it
    projects.createEmpty("Second");
    CHECK(projects.opening());
    frame(11.3);
    CHECK_FALSE(projects.opening());
    CHECK(projects.name() == "Second");
    CHECK(mix.master() == nullptr);
    CHECK_FALSE(mix.anySlotFilled());
    CHECK(projects.list().size() == 2);

    projects.open(file);
    frame(11.4);
    CHECK(projects.name() == "First");
    CHECK(mix.slot(0).gain == 0.75f);
    CHECK(mix.master() != nullptr);
}

TEST_CASE_FIXTURE(Fixture, "mix: undo and redo of parts, volumes, removed slots and dropped songs")
{
    setUpMix();
    projects.createFromMix();
    frame(1.0);
    const auto file = projects.file();
    projects.createEmpty();
    frame(2.0);
    projects.open(file);
    frame(3.0);
    CHECK_FALSE(mix.canUndo());  // another project starts anew
    const auto before = mix.capture();

    mix.setGain(0, 0.3f);
    frame(3.1);
    mix.clearSlot(0);
    frame(3.2);
    mix.removeSlot(1);
    frame(3.3);
    const auto after = mix.capture();
    mix.undo();
    mix.undo();
    frame(3.4);
    CHECK(mix.slot(0).gain == 0.3f);
    CHECK(mix.slot(0).ticket != 0);
    mix.undo();
    frame(3.5);
    CHECK(mix.capture() == before);
    CHECK_FALSE(mix.canUndo());
    mix.redo();
    mix.redo();
    mix.redo();
    frame(3.6);
    CHECK(mix.capture() == after);
    CHECK_FALSE(mix.canRedo());

    mix.undo();
    frame(3.7);
    mix.setGain(2, 0.4f);  // a new change: nothing to redo
    frame(3.8);
    CHECK_FALSE(mix.canRedo());

    REQUIRE(mix.dropSong(mix.master()->hash));
    frame(3.9);
    CHECK(mix.master() == nullptr);
    mix.undo();
    frame(4.0);
    CHECK(mix.master() != nullptr);
    CHECK(mix.projectSongs() == before.songs);
}

TEST_CASE_FIXTURE(Fixture, "mix: a drag is one undo step")
{
    setUpMix();
    frame(1.0);
    const float before = mix.slot(0).gain;
    mix.setDragging(true);
    for (const float g : {0.9f, 0.8f, 0.7f}) {
        mix.setGain(0, g);
        frame(1.1);
    }
    mix.setDragging(false);
    frame(1.2);
    mix.undo();
    CHECK(mix.slot(0).gain == before);
}

TEST_CASE_FIXTURE(Fixture, "mix: solo is not part of the project, and ends with it")
{
    setUpMix();
    frame(1.0);
    const auto before = mix.capture();
    mix.setSolo(0);
    frame(1.1);
    CHECK(mix.capture() == before);
    mix.apply(before);
    CHECK(mix.solo() == -1);
}

TEST_CASE("project names: found whatever the capitals and the spaces around them")
{
    using namespace sinter::project;
    CHECK(sameName("  Night Drive ", "night drive"));
    CHECK_FALSE(sameName("Night Drive", "Night Drive 2"));
    CHECK(nameContains("Night Drive 2", "DRIVE"));
    CHECK(nameContains("Night Drive", ""));
    CHECK_FALSE(nameContains("Night Drive", "day"));
    CHECK(trimmed(" \t a b ") == "a b");
    CHECK(trimmed("   ").empty());
}

TEST_CASE_FIXTURE(Fixture, "mix: scenes keep and bring back the parts, also after loading the project")
{
    setUpMix();
    CHECK_FALSE(mix.hasScene(0));
    CHECK_FALSE(mix.goToScene(0));
    REQUIRE(mix.saveScene(0));
    const auto first = mix.capture().slots;
    CHECK(mix.sceneNow() == 0);

    mix.setSection(0, 0);
    mix.setGain(0, 1.25f);
    mix.setSong(1, library.songs()[0].ticket);
    mix.setStem(1, 0);
    frame(1.0);
    CHECK(mix.sceneNow() == -1);
    REQUIRE(mix.saveScene(3));
    frame(1.5);

    REQUIRE(mix.goToScene(0));
    frame(2.0);
    CHECK(mix.sceneNow() == 0);
    CHECK(mix.slot(0).section == 1);
    CHECK(mix.slot(0).gain == 0.5f);
    CHECK(mix.slot(1).ticket == 0);
    CHECK_FALSE(mix.sceneWaiting());  // stopped: at once

    mix.undo();
    CHECK(mix.sceneNow() == 3);

    MixSession again(mixer, player, library);
    again.apply(mix.capture());
    CHECK(again.hasScene(0));
    REQUIRE(again.goToScene(0));
    CHECK(again.sceneNow() == 0);
    again.clearScene(0);
    CHECK_FALSE(again.hasScene(0));
}

TEST_CASE_FIXTURE(Fixture, "mix: while playing, a scene's parts and volumes land on one bar line")
{
    mixer.prepare(48000.0, 512);
    setUpMix();
    mix.setMute(0, false);
    mix.setSong(1, library.songs()[0].ticket);
    mix.setStem(1, 0);
    frame(0.0);
    REQUIRE(mix.saveScene(1));
    mix.clearSlot(1);
    mix.setGain(0, 1.0f);
    frame(0.1);
    mix.play();
    std::vector<float> left(512), right(512);
    float* out[] = {left.data(), right.data()};
    const auto run = [&](auto until) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!until() && std::chrono::steady_clock::now() < deadline) {
            mixer.render(out, 2, 512);
            frame(1.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        REQUIRE(until());
    };
    run([&] { return mixer.masterBeat() > -2.0 && mixer.playing(); });
    REQUIRE(mix.goToScene(1));
    CHECK(mix.sceneWaiting());
    run([&] { return !mix.sceneWaiting(); });
    const double bars = mixer.masterBeat() / 4.0;
    CHECK(bars - std::floor(bars) < 0.1);  // just after a bar line
    CHECK(mix.sceneNow() == 1);
    mix.stop();
}

TEST_CASE_FIXTURE(Fixture, "mix: one pick moves every part of a song to that section")
{
    setUpMix();  // slot 0: song 0, section 1
    const auto ticket = library.songs()[0].ticket;
    mix.setSong(1, ticket);
    mix.setStem(1, 0);
    mix.setSong(2, library.songs()[1].ticket);
    frame(0.0);
    CHECK(mix.partsOf(ticket) == 2);
    mix.setSongSection(ticket, 0);
    frame(0.0);
    CHECK(mix.slot(0).section == 0);
    CHECK(mix.slot(1).section == 0);
    CHECK(mix.slot(2).section == -1);  // another song
    mix.undo();  // one step
    CHECK(mix.slot(0).section == 1);
    CHECK(mix.slot(1).section == -1);
}

TEST_CASE_FIXTURE(Fixture, "mix: a scene's other section comes on the next bar, not on a phrase line")
{
    mixer.prepare(48000.0, 512);
    setUpMix();  // phrases of 8 bars
    mix.setMute(0, false);
    frame(0.0);
    REQUIRE(mix.saveScene(0));  // slot 0 plays section 1
    mix.setSection(0, 0);
    frame(0.0);
    mix.play();
    std::vector<float> left(512), right(512);
    float* out[] = {left.data(), right.data()};
    const auto run = [&](auto until) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!until() && std::chrono::steady_clock::now() < deadline) {
            mixer.render(out, 2, 512);
            frame(1.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        REQUIRE(until());
    };
    run([&] { return mixer.masterBeat() > 1.0 && mixer.playing(); });
    REQUIRE(mix.goToScene(0));
    run([&] { return !mix.sceneWaiting(); });
    CHECK(mixer.masterBeat() < 8.5);  // the next bar line (4), not the phrase line (32)
    CHECK(mix.slot(0).section == 1);
    CHECK(std::isnan(mixer.pendingSectionBeat(0)));
    mix.stop();
}

TEST_CASE_FIXTURE(Fixture, "mix: a scene asked for early waits for its bar line; the chain stops with playing")
{
    mixer.prepare(48000.0, 512);
    setUpMix();
    mix.setMute(0, false);
    frame(0.0);
    REQUIRE(mix.saveScene(0));
    mix.setSong(1, library.songs()[0].ticket);
    mix.setStem(1, 0);
    frame(0.0);
    REQUIRE(mix.saveScene(1));
    frame(0.1);
    mix.play();
    std::vector<float> left(512), right(512);
    float* out[] = {left.data(), right.data()};
    const auto run = [&](auto until) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!until() && std::chrono::steady_clock::now() < deadline) {
            mixer.render(out, 2, 512);
            frame(1.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        REQUIRE(until());
    };
    run([&] { return mixer.masterBeat() > 0.0 && mixer.playing(); });
    REQUIRE(mix.goToScene(0, 8.0));  // two bars ahead
    REQUIRE(mix.sceneComing());
    CHECK(mix.sceneComing()->scene == 0);
    CHECK(mix.sceneComing()->beat == 8.0);  // for the countdown
    run([&] { return !mix.sceneWaiting(); });
    CHECK(mixer.masterBeat() >= 8.0);
    CHECK(mixer.masterBeat() < 8.5);

    mix.chain().setBars(4);
    REQUIRE(mix.startChain());
    CHECK(mix.chain().on());
    CHECK(mix.sceneComing()->scene == 0);  // the first one, a bar from now
    mix.stop();
    frame(0.0);
    CHECK_FALSE(mix.chain().on());
}

TEST_CASE_FIXTURE(Fixture, "mix: sharing is kept per kind of stem, saved, and undone")
{
    setUpMix();
    mix.setSharing({"vocals", true, 2});
    frame(1.0);
    CHECK(mix.sharing("vocals") == project::Sharing{"vocals", true, 2});
    CHECK_FALSE(mix.sharing("drums").split);
    CHECK(mix.capture().sharing.size() == 1);
    mix.undo();
    CHECK(mix.capture().sharing.empty());
    mix.redo();
    MixSession again(mixer, player, library);
    again.apply(mix.capture());
    CHECK(again.sharing("vocals").turnBars == 2);
}

TEST_CASE_FIXTURE(Fixture, "mix: with a fade, a part comes in in its own slot and the old one goes")
{
    mixer.prepare(48000.0, 512);
    setUpMix();
    mix.setMute(0, false);
    frame(0.0);
    const auto ticket = library.songs()[0].ticket;
    CHECK(mix.bringIn(0, -1, {ticket, 0, -1}) == -1);  // stopped: at once
    mix.setChangeStyle({MixSession::Change::Fade, 1});
    mix.play();
    std::vector<float> left(512), right(512);
    float* out[] = {left.data(), right.data()};
    const auto run = [&](auto until) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!until() && std::chrono::steady_clock::now() < deadline) {
            mixer.render(out, 2, 512);
            frame(1.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        REQUIRE(until());
    };
    run([&] { return mixer.masterBeat() > 0.5 && mixer.playing(); });
    const int now = mix.bringIn(0, -1, {ticket, 0, -1});
    REQUIRE(now >= 0);
    CHECK(now != 0);
    CHECK(mix.leaving(0));
    CHECK(mix.slot(now).gain == 0.5f);
    frame(1.0);
    int filled = 0;
    for (const auto& s : mix.capture().slots) filled += s.song.hash.empty() ? 0 : 1;
    CHECK(filled == 1);  // the one that leaves is not part of the mix any more
    run([&] { return mix.slot(0).ticket == 0; });
    run([&] { return !mix.leaving(0); });
    CHECK(mix.slot(now).ticket == ticket);
    CHECK(mix.takeOut(now));
    mix.stop();
    frame(2.0);
    CHECK_FALSE(mix.leaving(now));
    CHECK(mix.slot(now).ticket == 0);
}
