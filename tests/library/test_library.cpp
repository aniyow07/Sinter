// Library import worker end to end, with a fake splitter (no GPU, no models).

#include "library/library.h"
#include "library/overrides.h"
#include "library/roles.h"
#include "library/stem_cache.h"
#include "separation/stem_splitter.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <thread>

using namespace sinter;
using namespace sinter::library;

namespace {

// Splits by copying the mix into every stem, counting calls.
Library::SplitFunction fakeSplitter(std::atomic<int>& calls)
{
    return [&calls](const separation::Planar& mix, const std::function<bool(double)>& progress) {
        ++calls;
        progress(0.5);
        separation::Stems stems;
        stems.vocals = stems.drums = stems.bass = stems.other = mix;
        return std::optional<separation::Stems>(std::move(stems));
    };
}

// "Finds" a beat every 0.5 s with Beat 1 on every 4th, counting calls.
Library::BeatFunction fakeBeats(std::atomic<int>& calls)
{
    return [&calls](const separation::Planar& channels, double sampleRate) {
        ++calls;
        BeatRecord r;
        const double seconds = static_cast<double>(channels.at(0).size()) / sampleRate;
        for (double t = 0.0; t < seconds; t += 0.5) {
            if (r.beats.size() % 4 == 0) r.downbeats.push_back(static_cast<std::int32_t>(r.beats.size()));
            r.beats.push_back(t);
        }
        return r;
    };
}

// "Detects" A minor, 12 cents sharp, counting calls.
Library::KeyFunction fakeKey(std::atomic<int>& calls)
{
    return [&calls](const separation::Planar&, double) {
        ++calls;
        KeyRecord r;
        r.key = 19;
        r.confidence = 0.9f;
        r.probabilities[19] = 0.9f;
        r.tuningCents = 12.0;
        return r;
    };
}

void waitIdle(Library& library)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (library.busy() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE_FALSE(library.busy());
    library.update();
}

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

TEST_CASE("Library splits a new song once and finds it again by file, by audio after a rename, and after a restart")
{
    test::TempDir dir("library");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100), test::sine(220, 44100, 44100)});
    std::atomic<int> splits{0};

    {
        Library library({cache, fakeSplitter(splits)});
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        const SongEntry& e = library.songs()[0];
        CHECK_MESSAGE(e.state == SongEntry::State::Ready, e.error);
        CHECK_FALSE(e.fromCache);
        CHECK(e.songId > 0);
        CHECK(e.title == "song");
        CHECK(e.durationSeconds == doctest::Approx(1.0));
        REQUIRE(e.stems.size() == 4);
        CHECK(std::filesystem::exists(library.stemPath(e.stems[0])));
        CHECK(splits == 1);
        for (const auto& stem : e.stems) {  // measured on import
            CHECK_MESSAGE(stem.loudness, stem.type);
            CHECK_MESSAGE(stemMeasured(stem), stem.type);
            REQUIRE(stem.features);
            CHECK(stem.features->frames() == 2);  // 1 s in 0.5 s frames
        }

        // Same file again: no split, same list entry.
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        CHECK(library.songs().size() == 1);
        CHECK(library.songs()[0].fromCache);
        CHECK(splits == 1);

        // Renamed: recognised by its audio.
        const auto renamed = dir.path() / std::filesystem::path(u8"renamed é.wav");  // non-ASCII name
        std::filesystem::rename(song, renamed);
        REQUIRE(library.import(utf8(renamed)));
        waitIdle(library);
        CHECK(library.songs().size() == 1);
        CHECK(library.songs()[0].state == SongEntry::State::Ready);
        CHECK(library.songs()[0].path == utf8(renamed));
        CHECK(splits == 1);
    }

    // Restart: the saved song is listed, ready, without importing.
    Library restarted({cache, fakeSplitter(splits)});
    waitIdle(restarted);
    REQUIRE(restarted.songs().size() == 1);
    CHECK(restarted.songs()[0].state == SongEntry::State::Ready);
    for (const auto& stem : restarted.songs()[0].stems) {  // read back
        CHECK(stem.loudness);
        CHECK(stemMeasured(stem));
    }
    CHECK(splits == 1);
}

TEST_CASE("Library splits a file again when its audio changed")
{
    test::TempDir dir("library_changed");
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 22050)});
    std::atomic<int> splits{0};
    Library library({dir.path() / "cache", fakeSplitter(splits)});
    REQUIRE(library.import(utf8(song)));
    waitIdle(library);

    test::writeWav16(song, 44100, {test::sine(330, 44100, 30000)});  // different audio and size
    REQUIRE(library.import(utf8(song)));
    waitIdle(library);
    CHECK(splits == 2);
    CHECK(library.songs().size() == 2);  // two different songs (by audio)
    for (const auto& e : library.songs()) CHECK_MESSAGE(e.state == SongEntry::State::Ready, e.error);
}

TEST_CASE("Library reports a missing file")
{
    test::TempDir dir("library_missing");
    std::atomic<int> splits{0};
    Library library({dir.path() / "cache", fakeSplitter(splits)});
    REQUIRE(library.import(utf8(dir.path() / "nope.mp3")));
    waitIdle(library);
    REQUIRE(library.songs().size() == 1);
    CHECK(library.songs()[0].state == SongEntry::State::Failed);
    CHECK(!library.songs()[0].error.empty());
    CHECK(splits == 0);
}

// Optional: a real import with the GPU splitter. Set SINTER_TEST_LIBRARY_SONG to a song (a short one).
TEST_CASE("Library imports a real song with the real splitter (optional)")
{
    const char* path = std::getenv("SINTER_TEST_LIBRARY_SONG");
    if (path == nullptr || *path == '\0') return;
    test::TempDir dir("library_real");
    const char* models = std::getenv("SINTER_TEST_MODELS");  // e.g. of an installed Sinter
    Library library(Library::defaultSettings(dir.path(), models != nullptr ? std::filesystem::path(models)
                                                                           : std::filesystem::path(SINTER_SOURCE_DIR) / "models"));
    REQUIRE(library.import(path));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    while (library.busy() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    library.update();
    REQUIRE(library.songs().size() == 1);
    const SongEntry& e = library.songs()[0];
    REQUIRE_MESSAGE(e.state == SongEntry::State::Ready, e.error);
    for (const auto& stem : e.stems) {
        MESSAGE(stem.type << ": gain " << stem.gain << ", " << std::filesystem::file_size(library.stemPath(stem)) / 1e6 << " MB");
        CHECK(std::filesystem::exists(library.stemPath(stem)));
    }
}

TEST_CASE("Library finds beats on import, and for songs saved before beats existed")
{
    test::TempDir dir("library_beats");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 2 * 44100)});  // 2 s
    std::atomic<int> splits{0}, beatCalls{0};

    {  // Imported without beat tracking (like songs imported before it existed).
        Library library({cache, fakeSplitter(splits)});
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        CHECK_FALSE(library.songs()[0].beats);
    }
    {  // Restart with beats: found from the original file, without splitting again.
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1"});
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        const SongEntry& e = library.songs()[0];
        CHECK(e.state == SongEntry::State::Ready);
        REQUIRE_MESSAGE(e.beats, e.beatError);
        CHECK(e.beats->beats == std::vector<double>{0.0, 0.5, 1.0, 1.5});
        CHECK(e.beats->downbeats == std::vector<std::int32_t>{0});
        CHECK(e.beats->modelVersion == "fake/1");
        CHECK(beatCalls == 1);
        CHECK(splits == 1);
    }
    {  // Next start: stored, nothing to do.
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1"});
        waitIdle(library);
        REQUIRE(library.songs()[0].beats);
        CHECK(beatCalls == 1);
    }
    {  // A new beat model version: found again, this time from the stems (original file gone).
        std::filesystem::remove(song);
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2"});
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE_MESSAGE(e.beats, e.beatError);
        CHECK(e.beats->modelVersion == "fake/2");
        CHECK(e.beats->beats.size() == 4);
        CHECK(beatCalls == 2);
    }
    {  // A new song imported with beat tracking on gets them right away.
        const auto other = dir.path() / "other.wav";
        test::writeWav16(other, 44100, {test::sine(330, 44100, 44100)});  // 1 s
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2"});
        REQUIRE(library.import(utf8(other)));
        waitIdle(library);
        REQUIRE(library.songs().size() == 2);
        const auto& songs = library.songs();
        const auto it = std::find_if(songs.begin(), songs.end(), [](const SongEntry& s) { return s.title == "other"; });
        REQUIRE(it != songs.end());
        const SongEntry& e = *it;
        REQUIRE_MESSAGE(e.beats, e.beatError);
        CHECK(e.beats->beats == std::vector<double>{0.0, 0.5});
        CHECK(beatCalls == 3);
        CHECK(splits == 2);
    }
}

TEST_CASE("Library finds the key with the beats, and again only for a new key model")
{
    test::TempDir dir("library_keys");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100)});
    std::atomic<int> splits{0}, beatCalls{0}, keyCalls{0};

    {  // Imported with beats only (like songs imported before key detection existed).
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1"});
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        CHECK_FALSE(library.songs()[0].key);
    }
    {  // Restart with key detection: only the key is found, the beats are kept.
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1", fakeKey(keyCalls), "key/1"});
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE_MESSAGE(e.key, e.keyError);
        CHECK(e.key->key == 19);
        CHECK(e.key->tuningCents == doctest::Approx(12.0));
        CHECK(e.key->modelVersion == "key/1");
        REQUIRE(e.beats);
        CHECK(keyCalls == 1);
        CHECK(beatCalls == 1);
    }
    {  // Next start: nothing to do. A new key model: only the key again.
        { Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1", fakeKey(keyCalls), "key/1"}); waitIdle(library); }
        CHECK(keyCalls == 1);
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1", fakeKey(keyCalls), "key/2"});
        waitIdle(library);
        CHECK(library.songs()[0].key->modelVersion == "key/2");
        CHECK(keyCalls == 2);
        CHECK(beatCalls == 1);
        CHECK(splits == 1);
    }
}

TEST_CASE("Library keeps manual fixes across a restart and a new analysis")
{
    test::TempDir dir("library_overrides");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100 * 4)});
    std::atomic<int> splits{0}, beatCalls{0}, keyCalls{0};
    Overrides fixes;
    fixes.beatOneShift = 1;
    fixes.tempoScale = -1;
    fixes.key = 0;

    {
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1", fakeKey(keyCalls), "key/1"});
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE(e.beats);
        CHECK(e.beats->beats.size() == 8);  // 4 s at a beat every 0.5 s
        library.setOverrides(e.ticket, fixes);
        // Applied at once: /2 keeps 0, 1, 2, 3 s; Beat 1 (0 s, 2 s) moves one beat later.
        CHECK(e.beats->beats == std::vector<double>{0.0, 1.0, 2.0, 3.0});
        CHECK(e.beats->downbeats == std::vector<std::int32_t>{1, 3});
        CHECK(e.key->key == 0);
        CHECK(e.detectedKey->key == 19);
        waitIdle(library);  // saved
    }
    for (const char* beatModel : {"fake/1", "fake/2"}) {  // a restart, then a new beat model
        INFO(beatModel);
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), beatModel, fakeKey(keyCalls), "key/1"});
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        CHECK(e.overrides == fixes);
        REQUIRE(e.beats);
        CHECK(e.beats->modelVersion == beatModel);
        CHECK(e.beats->downbeats == std::vector<std::int32_t>{1, 3});
        CHECK(e.key->key == 0);
    }
    CHECK(beatCalls == 2);  // found again for the new model, fixes kept
    {  // Reset: back to what was detected.
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2", fakeKey(keyCalls), "key/1"});
        waitIdle(library);
        library.setOverrides(library.songs()[0].ticket, Overrides{});
        waitIdle(library);
    }
    Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2", fakeKey(keyCalls), "key/1"});
    waitIdle(library);
    CHECK(library.songs()[0].overrides.empty());
    CHECK(library.songs()[0].key->key == 19);
    CHECK(library.songs()[0].beats->beats.size() == 8);
}

TEST_CASE("Library saves sections with their keys on the bar grid, finds them again only for a new model, and follows Beat 1 fixes")
{
    test::TempDir dir("library_sections");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100 * 16)});  // 16 s: Beat 1 every 2 s
    std::atomic<int> splits{0}, beatCalls{0}, keyCalls{0}, sectionCalls{0};
    const Library::SectionFunction fakeSections = [&sectionCalls](const separation::Planar&, double) {
        ++sectionCalls;
        return std::vector<SectionRecord>{{0.0, 2.9, "intro"}, {2.9, 9.2, "verse"}, {9.2, 16.0, "chorus"}};
    };
    auto settings = [&](const char* sectionModel, const char* keyModel) {
        return Library::Settings{cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1",
                                 fakeKey(keyCalls), keyModel, fakeSections, sectionModel};
    };

    {
        Library library(settings("sections/1", "key/1"));
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE_MESSAGE(e.sections.size() == 3, e.sectionError);
        // 2.9 s snaps to 2 s (bar 1), 9.2 s to 10 s (bar 5); the last section runs to the end.
        CHECK(e.sections[0].label == "intro");
        CHECK(e.sections[0].startBar == 0);
        CHECK(e.sections[0].endBar == 1);
        CHECK(e.sections[1].startBar == 1);
        CHECK(e.sections[1].start == doctest::Approx(2.0));
        CHECK(e.sections[1].endBar == 5);
        CHECK(e.sections[2].end == doctest::Approx(16.0));
        REQUIRE(e.detectedSections);
        CHECK(e.detectedSections->sections[1].start == doctest::Approx(2.9));  // stored as found
        // Keys: the intro is too short for one; the others get the key detector's answer.
        CHECK_FALSE(e.sections[0].key);
        REQUIRE(e.sections[1].key);
        CHECK(*e.sections[1].key == 19);
        CHECK(e.sections[1].keyConfidence == doctest::Approx(0.9f));
        CHECK(e.sections[2].key == 19);
        CHECK(keyCalls == 3);  // the song, then 2 sections

        // Beat 1 one beat later: bars at 0.5, 2.5, 4.5 ... s; 2.9 s snaps to 2.5 s, 9.2 s to 8.5 s.
        Overrides fixes;
        fixes.beatOneShift = 1;
        library.setOverrides(e.ticket, fixes);
        CHECK(e.sections[1].start == doctest::Approx(2.5));
        CHECK(e.sections[2].start == doctest::Approx(8.5));
        CHECK(e.sections[2].key == 19);
        waitIdle(library);
    }
    {  // Restart: loaded, not found again.
        Library library(settings("sections/1", "key/1"));
        waitIdle(library);
        CHECK(library.songs()[0].sections.size() == 3);
        CHECK(library.songs()[0].sections[1].start == doctest::Approx(2.5));
        CHECK(library.songs()[0].sections[1].key == 19);
        CHECK(sectionCalls == 1);
        CHECK(keyCalls == 3);
    }
    for (const char* model : {"sections/1", "sections/2"}) {  // The model's files are gone: what was found stays, whatever model found it.
        INFO(model);
        Library::Settings without = settings(model, "key/1");
        without.sections = {};
        Library library(without);
        CHECK_FALSE(library.findsSections());
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        CHECK(e.state == SongEntry::State::Ready);
        REQUIRE(e.sections.size() == 3);
        CHECK(e.sections[1].start == doctest::Approx(2.5));
        CHECK(e.sections[1].key == 19);
        CHECK(sectionCalls == 1);
        CHECK(keyCalls == 3);
        CHECK(beatCalls == 1);
    }
    {  // A new section model: found again with their keys; the beats and song key are kept.
        Library library(settings("sections/2", "key/1"));
        waitIdle(library);
        CHECK(library.songs()[0].sections[1].key == 19);
        CHECK(sectionCalls == 2);
        CHECK(keyCalls == 5);
        CHECK(beatCalls == 1);
    }
    {  // A new key model: the song's key and the section keys again.
        Library library(settings("sections/2", "key/2"));
        waitIdle(library);
        CHECK(sectionCalls == 3);
        CHECK(keyCalls == 8);
        CHECK(beatCalls == 1);
    }
}

TEST_CASE("Library keeps hand-edited sections across a restart and a new section model")
{
    test::TempDir dir("library_section_fixes");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100 * 16)});  // 16 s: Beat 1 every 2 s
    std::atomic<int> splits{0}, beatCalls{0}, keyCalls{0}, sectionCalls{0};
    const Library::SectionFunction fakeSections = [&sectionCalls](const separation::Planar&, double) {
        ++sectionCalls;
        return std::vector<SectionRecord>{{0.0, 2.9, "intro"}, {2.9, 9.2, "verse"}, {9.2, 16.0, "chorus"}};
    };
    auto settings = [&](const char* sectionModel) {
        return Library::Settings{cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1",
                                 fakeKey(keyCalls), "key/1", fakeSections, sectionModel};
    };
    Overrides fixes;
    {
        Library library(settings("sections/1"));
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE(e.sections.size() == 3);
        // The verse starts a bar later (bar 2, 4 s) and the chorus becomes a bridge.
        const std::vector<double> barStarts{0.0, 2.0, 4.0, 6.0, 8.0, 10.0, 12.0, 14.0};
        fixes.sections = sectionFixesOnBars(std::vector<int>{0, 2, 5}, std::vector<std::string>{"intro", "verse", "bridge"},
                                            barStarts);
        library.setOverrides(e.ticket, fixes);
        REQUIRE(e.sections.size() == 3);
        CHECK(e.sections[1].startBar == 2);
        CHECK(e.sections[1].start == doctest::Approx(4.0));
        CHECK(e.sections[2].label == "bridge");
        CHECK(e.sections[2].key == 19);  // the detected chorus's key
        waitIdle(library);
    }
    for (const char* model : {"sections/1", "sections/2"}) {  // a restart, then a new section model
        INFO(model);
        Library library(settings(model));
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        CHECK(e.overrides == fixes);
        REQUIRE(e.sections.size() == 3);
        CHECK(e.sections[1].startBar == 2);
        CHECK(e.sections[2].label == "bridge");
        CHECK(e.detectedSections->sections[2].label == "chorus");
    }
    CHECK(sectionCalls == 2);  // found again for the new model, the hand edits kept
}

TEST_CASE("Library suggests each stem's role on import, and keeps the user's roles across a restart and a new analysis")
{
    test::TempDir dir("library_roles");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100 * 4)});
    std::atomic<int> splits{0}, beatCalls{0}, keyCalls{0};
    // The fake splitter puts the mix in every stem: vocals everywhere, so each stem gets its type's role.
    const std::vector<Role> suggested{Role::Lead, Role::Groove, Role::LowEnd, Role::Texture};

    auto typesOf = [](const SongEntry& e) {
        std::vector<std::string> types;
        for (const auto& s : e.stems) types.push_back(s.type);
        return types;
    };
    {
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/1", fakeKey(keyCalls), "key/1"});
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        REQUIRE(typesOf(e) == std::vector<std::string>{"vocals", "drums", "bass", "other"});
        CHECK(e.roles == suggested);
        for (const auto& s : e.stems) CHECK((s.suggestedRole && s.suggestedRole->version == kRoleRuleVersion));

        Overrides fixes;
        fixes.setRole("other", Role::Lead);
        library.setOverrides(e.ticket, fixes);
        CHECK(e.roles == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Lead});  // at once
        waitIdle(library);  // saved
    }
    for (const char* beatModel : {"fake/1", "fake/2"}) {  // a restart, then a re-analysis by a new beat model
        INFO(beatModel);
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), beatModel, fakeKey(keyCalls), "key/1"});
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        CHECK(e.roles == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Lead});
        REQUIRE(e.stems.size() == 4);
        CHECK(e.stems[3].suggestedRole->role == Role::Texture);  // the suggestion is kept apart
    }
    {  // Back to the suggestion.
        Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2", fakeKey(keyCalls), "key/1"});
        waitIdle(library);
        Overrides o = library.songs()[0].overrides;
        o.setRole("other", std::nullopt);
        library.setOverrides(library.songs()[0].ticket, o);
        waitIdle(library);
    }
    Library library({cache, fakeSplitter(splits), fakeBeats(beatCalls), "fake/2", fakeKey(keyCalls), "key/1"});
    waitIdle(library);
    CHECK(library.songs()[0].roles == suggested);
    CHECK(library.songs()[0].overrides.empty());
    CHECK(splits == 1);
}

namespace {

// Shares "other" out as 1/2 other, 1/4 guitar, 1/4 piano, counting calls; checks the inputs.
Library::SixSplitFunction fakeSixSplitter(std::atomic<int>& calls)
{
    return [&calls](const separation::Planar& instrumental, const separation::Planar& other,
                    const std::function<bool(double)>& progress) {
        ++calls;
        REQUIRE(instrumental.size() == 2);
        REQUIRE(other.size() == 2);
        REQUIRE(instrumental[0].size() == other[0].size());
        progress(0.5);
        separation::SixStems six;
        six.other = six.guitar = six.piano = other;
        for (auto* part : {&six.other, &six.guitar, &six.piano})
            for (auto& channel : *part)
                for (float& v : channel) v *= part == &six.other ? 0.5f : 0.25f;
        return std::optional<separation::SixStems>(std::move(six));
    };
}

}  // namespace

TEST_CASE("Library splits a song in 6: guitar and piano added, measured, roles suggested, kept after a restart")
{
    test::TempDir dir("library_six");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100), test::sine(220, 44100, 44100)});
    std::atomic<int> splits{0}, sixSplits{0};
    {
        Library::Settings settings{cache, fakeSplitter(splits)};
        settings.splitSix = fakeSixSplitter(sixSplits);
        Library library(settings);
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        const std::int64_t ticket = library.songs()[0].ticket;
        CHECK(library.canSplitInSix(library.songs()[0]));
        REQUIRE(library.splitInSix(ticket));
        CHECK(library.songs()[0].splittingSix);
        CHECK_FALSE(library.splitInSix(ticket));  // already queued
        waitIdle(library);
        const SongEntry& e = library.songs()[0];
        CHECK_MESSAGE(e.sixError.empty(), e.sixError);
        CHECK(e.state == SongEntry::State::Ready);
        CHECK_FALSE(e.splittingSix);
        CHECK(sixSplits == 1);
        REQUIRE(e.stems.size() == 6);
        const char* types[] = {"vocals", "drums", "bass", "other", "guitar", "piano"};
        for (size_t i = 0; i < 6; ++i) {
            CHECK(e.stems[i].type == types[i]);
            CHECK_MESSAGE(stemMeasured(e.stems[i]), e.stems[i].type);
            CHECK(std::filesystem::exists(library.stemPath(e.stems[i])));
            CHECK(e.stems[i].suggestedRole);
        }
        CHECK(e.stems[3].file.ends_with("other_6s.flac"));
        CHECK(e.stems[4].modelVersion == kSixStemModelVersion);
        // The fake makes "other" the same tone as the mix; quieter by its share (1/2: -6 dB).
        REQUIRE(e.stems[3].loudness);
        REQUIRE(e.stems[4].loudness);
        CHECK(*e.stems[3].loudness - *e.stems[4].loudness == doctest::Approx(6.02).epsilon(0.02));
        REQUIRE(e.roles.size() == 6);
        CHECK(e.roles[4] == typeRole("guitar"));
        CHECK_FALSE(library.canSplitInSix(e));  // already in 6
        CHECK_FALSE(library.splitInSix(ticket));

        // Imported again: the same 6 stems, no split.
        REQUIRE(library.import(utf8(song)));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        CHECK(library.songs()[0].stems.size() == 6);
        CHECK(splits == 1);
    }
    Library restarted({cache, fakeSplitter(splits)});
    waitIdle(restarted);
    REQUIRE(restarted.songs().size() == 1);
    const SongEntry& e = restarted.songs()[0];
    CHECK(e.state == SongEntry::State::Ready);
    CHECK(e.stems.size() == 6);
    CHECK_FALSE(restarted.canSplitInSix(e));  // no 6-stem splitter here, and split already
    CHECK(splits == 1);
}

TEST_CASE("Library: a failed 6-stem split leaves the song in 4 stems")
{
    test::TempDir dir("library_six_fail");
    const auto cache = dir.path() / "cache";
    const auto song = dir.path() / "song.wav";
    test::writeWav16(song, 44100, {test::sine(440, 44100, 44100), test::sine(220, 44100, 44100)});
    std::atomic<int> splits{0};
    Library::Settings settings{cache, fakeSplitter(splits)};
    settings.splitSix = [](const separation::Planar&, const separation::Planar&,
                           const std::function<bool(double)>&) -> std::optional<separation::SixStems> {
        throw std::runtime_error("no htdemucs_6s here");
    };
    Library library(settings);
    REQUIRE(library.import(utf8(song)));
    waitIdle(library);
    REQUIRE(library.splitInSix(library.songs()[0].ticket));
    waitIdle(library);
    const SongEntry& e = library.songs()[0];
    CHECK(e.state == SongEntry::State::Ready);
    CHECK(e.stems.size() == 4);
    CHECK(e.sixError == "no htdemucs_6s here");
    CHECK(library.canSplitInSix(e));  // can be tried again
}

TEST_CASE("Library deletes a song: stems and data gone, the original file and other songs untouched")
{
    test::TempDir dir("library_remove");
    const auto cache = dir.path() / "cache";
    const auto a = dir.path() / "a.wav", b = dir.path() / "b.wav";
    test::writeWav16(a, 44100, {test::sine(440, 44100, 44100)});
    test::writeWav16(b, 44100, {test::sine(330, 44100, 44100)});
    const auto size = std::filesystem::file_size(a);
    std::atomic<int> splits{0};
    {
        Library library({cache, fakeSplitter(splits)});
        REQUIRE(library.import(utf8(a)));
        REQUIRE(library.import(utf8(b)));
        CHECK_FALSE(library.remove(library.songs()[0].ticket));  // still importing
        waitIdle(library);
        REQUIRE(library.songs().size() == 2);
        const SongEntry song = library.songs()[0];
        const auto folder = library.stemPath(song.stems[0]).parent_path();
        const auto otherStem = library.stemPath(library.songs()[1].stems[0]);
        Overrides fixes;
        fixes.beatOneShift = 1;
        library.setOverrides(song.ticket, fixes);

        // A stem file in use: nothing is deleted, and it can be tried again.
        {
            std::ifstream inUse(library.stemPath(song.stems[0]), std::ios::binary);
            REQUIRE(inUse.good());
            REQUIRE(library.remove(song.ticket));
            CHECK(library.songs()[0].removing);
            CHECK_FALSE(library.remove(song.ticket));  // already asked
            waitIdle(library);
            REQUIRE(library.songs().size() == 2);
            CHECK_FALSE(library.songs()[0].removing);
            CHECK_FALSE(library.songs()[0].removeError.empty());
            CHECK(std::filesystem::exists(library.stemPath(song.stems[3])));
        }
        REQUIRE(library.remove(song.ticket));
        waitIdle(library);
        REQUIRE(library.songs().size() == 1);
        CHECK(library.songs()[0].title == "b");
        CHECK_FALSE(std::filesystem::exists(folder));
        CHECK(std::filesystem::exists(otherStem));
        CHECK(std::filesystem::file_size(a) == size);  // the original
    }
    Library library({cache, fakeSplitter(splits)});  // still gone after a restart
    waitIdle(library);
    REQUIRE(library.songs().size() == 1);
    CHECK(library.songs()[0].state == SongEntry::State::Ready);
    REQUIRE(library.import(utf8(a)));  // a full import again, without the old fixes
    waitIdle(library);
    REQUIRE(library.songs().size() == 2);
    CHECK(splits == 3);
    CHECK(library.songs()[1].overrides.empty());
}

TEST_CASE("Library removes a failed import from the list")
{
    test::TempDir dir("library_remove_failed");
    std::atomic<int> splits{0};
    Library library({dir.path() / "cache", fakeSplitter(splits)});
    REQUIRE(library.import(utf8(dir.path() / "missing.wav")));
    waitIdle(library);
    REQUIRE(library.songs().size() == 1);
    CHECK(library.remove(library.songs()[0].ticket));
    library.update();
    CHECK(library.songs().empty());
}

TEST_CASE("Deleting a stem folder: only a real hash, put back if the database fails, leftovers swept")
{
    test::TempDir dir("library_delete_folder");
    const auto stems = dir.path() / "stems";
    const std::string hash(64, 'a');
    std::filesystem::create_directories(stems / hash);
    std::ofstream(stems / hash / "vocals.flac") << "x";
    for (const std::string bad : {"", ".", "..", "abc", "../../something"})
        CHECK_THROWS_AS(deleteStemFolder(dir.path(), bad, [] {}), std::invalid_argument);
    CHECK_THROWS(deleteStemFolder(dir.path(), hash, [] { throw std::runtime_error("database"); }));
    CHECK(std::filesystem::exists(stems / hash / "vocals.flac"));

    bool committed = false;
    deleteStemFolder(dir.path(), std::string(64, 'b'), [&] { committed = true; });  // no folder: fine
    CHECK(committed);
    std::filesystem::create_directories(stems / (hash + ".deleted"));
    sweepDeletedStems(dir.path());
    CHECK_FALSE(std::filesystem::exists(stems / (hash + ".deleted")));
    CHECK(std::filesystem::exists(stems / hash));
}
