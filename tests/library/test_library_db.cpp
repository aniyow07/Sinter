// LibraryDb: schema, songs and stems round trip in a temp folder.

#include "library/library_db.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

using namespace sinter::library;

namespace {

SongRecord song(const std::string& hash, const std::string& path)
{
    SongRecord s;
    s.hash = hash;
    s.path = path;
    s.fileSize = 1234;
    s.fileTime = 5678;
    s.title = "Song " + hash;
    s.durationSeconds = 180.5;
    return s;
}

}  // namespace

TEST_CASE("LibraryDb creates the schema and opens it again")
{
    sinter::test::TempDir dir("db_schema");
    std::string error;
    {
        auto db = LibraryDb::open(dir.path() / "library.db", error);
        REQUIRE_MESSAGE(db != nullptr, error);
        CHECK(db->schemaVersion() == LibraryDb::kSchemaVersion);
        CHECK(db->allSongs().empty());
        db->saveSong(song("aa", "C:/music/a.mp3"));
    }
    auto again = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(again != nullptr, error);
    CHECK(again->schemaVersion() == LibraryDb::kSchemaVersion);
    CHECK(again->allSongs().size() == 1);
}

TEST_CASE("LibraryDb finds songs by hash and by file, and updates a moved song")
{
    sinter::test::TempDir dir("db_songs");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);

    const auto id = db->saveSong(song("aa", "C:/music/a.mp3"));
    db->saveSong(song("bb", "C:/music/\xC3\xA9t\xC3\xA9.mp3"));  // non-ASCII path (UTF-8)

    auto byHash = db->findByHash("aa");
    REQUIRE(byHash);
    CHECK(byHash->id == id);
    CHECK(byHash->title == "Song aa");
    CHECK(byHash->durationSeconds == doctest::Approx(180.5));
    CHECK(db->findByFile("C:/music/a.mp3", 1234, 5678));
    CHECK_FALSE(db->findByFile("C:/music/a.mp3", 1234, 9999));  // edited file: decode again
    CHECK(db->findByFile("C:/music/\xC3\xA9t\xC3\xA9.mp3", 1234, 5678));
    CHECK_FALSE(db->findByHash("cc"));

    // Same audio seen at a new path: same id, new path.
    SongRecord moved = song("aa", "D:/new/a renamed.mp3");
    const auto added = db->findByHash("aa")->addedAt;
    CHECK(added > 0);
    CHECK(db->saveSong(moved) == id);
    CHECK(db->findByHash("aa")->addedAt == added);  // still the day it first came in
    CHECK(db->findByHash("aa")->path == "D:/new/a renamed.mp3");
    CHECK(db->allSongs().size() == 2);
}

TEST_CASE("LibraryDb stores and replaces a song's stems")
{
    sinter::test::TempDir dir("db_stems");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));

    db->setStems(id, {{"vocals", "stems/aa/vocals.flac", 1.25f, "v1"}, {"drums", "stems/aa/drums.flac", 1.0f, "v1"}});
    auto stems = db->stems(id);
    REQUIRE(stems.size() == 2);
    CHECK(stems[0].type == "vocals");
    CHECK(stems[0].file == "stems/aa/vocals.flac");
    CHECK(stems[0].gain == doctest::Approx(1.25f));
    CHECK(stems[0].modelVersion == "v1");

    db->setStems(id, {{"bass", "stems/aa/bass.flac", 1.0f, "v2"}});
    stems = db->stems(id);
    REQUIRE(stems.size() == 1);
    CHECK(stems[0].modelVersion == "v2");
}

TEST_CASE("LibraryDb stores and replaces a song's beats")
{
    sinter::test::TempDir dir("db_beats");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    CHECK_FALSE(db->beats(id));

    db->setBeats(id, {{0.5, 1.0, 1.5, 2.0, 2.5}, {0, 4}, "beat/1"});
    auto beats = db->beats(id);
    REQUIRE(beats);
    CHECK(beats->beats == std::vector<double>{0.5, 1.0, 1.5, 2.0, 2.5});
    CHECK(beats->downbeats == std::vector<std::int32_t>{0, 4});
    CHECK(beats->modelVersion == "beat/1");

    db->setBeats(id, {{}, {}, "beat/2"});  // a song with no beats found
    beats = db->beats(id);
    REQUIRE(beats);
    CHECK(beats->beats.empty());
    CHECK(beats->modelVersion == "beat/2");

    CHECK_THROWS(db->setBeats(id, {{0.5}, {1}, "beat/2"}));  // Beat 1 index past the last beat
}

TEST_CASE("LibraryDb stores and replaces a song's key")
{
    sinter::test::TempDir dir("db_keys");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    CHECK_FALSE(db->key(id));

    KeyRecord k;
    k.probabilities[19] = 0.75f;
    k.probabilities[0] = 0.25f;
    k.key = 19;
    k.confidence = 0.75f;
    k.tuningCents = -12.0;
    k.modelVersion = "key/1";
    db->setKey(id, k);
    auto got = db->key(id);
    REQUIRE(got);
    CHECK(got->key == 19);
    CHECK(got->confidence == doctest::Approx(0.75f));
    CHECK(got->probabilities == k.probabilities);
    CHECK(got->tuningCents == doctest::Approx(-12.0));
    CHECK(got->modelVersion == "key/1");

    k.key = 0;
    k.modelVersion = "key/2";
    db->setKey(id, k);
    CHECK(db->key(id)->key == 0);
    CHECK(db->key(id)->modelVersion == "key/2");

    k.key = 24;
    CHECK_THROWS(db->setKey(id, k));
}

TEST_CASE("LibraryDb stores and replaces a song's sections")
{
    sinter::test::TempDir dir("db_sections");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    CHECK_FALSE(db->sections(id));

    SectionsRecord r{{{0.0, 12.5, "intro"}, {12.5, 40.0, "verse", 19, 0.8f}, {40.0, 180.5, "chorus"}}, "songformer/1"};
    db->setSections(id, r);
    auto got = db->sections(id);
    REQUIRE(got);
    REQUIRE(got->sections.size() == 3);
    CHECK(got->modelVersion == "songformer/1");
    CHECK(got->sections[1].start == doctest::Approx(12.5));
    CHECK(got->sections[1].end == doctest::Approx(40.0));
    CHECK(got->sections[1].label == "verse");
    CHECK(got->sections[1].key == 19);
    CHECK(got->sections[1].keyConfidence == doctest::Approx(0.8f));
    CHECK_FALSE(got->sections[0].key);

    // Replaced as a whole: fewer sections leave no old rows behind.
    r = SectionsRecord{{{0.0, 180.5, "verse"}}, "songformer/2"};
    db->setSections(id, r);
    got = db->sections(id);
    REQUIRE(got);
    CHECK(got->sections.size() == 1);
    CHECK(got->modelVersion == "songformer/2");
}

TEST_CASE("LibraryDb stores, replaces and removes a song's manual fixes")
{
    sinter::test::TempDir dir("db_overrides");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    CHECK(db->overrides(id).empty());

    Overrides o;
    o.beatOneShift = -1;
    o.tempoScale = 1;
    o.key = 7;
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);

    o.key.reset();  // NULL in the table
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);

    o.sections = {{0.0, "intro"}, {12.0, "verse"}, {40.5, "chorus"}};  // hand-edited sections
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);
    o.sections = {{0.0, "verse"}};  // fewer: no old rows left behind
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);

    Overrides onlySections;  // sections alone are a fix too
    onlySections.sections = {{0.0, "verse"}, {20.0, "chorus"}};
    db->setOverrides(id, onlySections);
    CHECK(db->overrides(id) == onlySections);

    db->setOverrides(id, Overrides{});  // reset: the rows go
    CHECK(db->overrides(id).empty());

    o.key = 24;
    CHECK_THROWS(db->setOverrides(id, o));
}

TEST_CASE("LibraryDb stores each stem's loudness")
{
    sinter::test::TempDir dir("db_loudness");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    std::vector<StemRecord> stems{{"vocals", "v.flac", 1.0f, "m/1"}, {"drums", "d.flac", 0.5f, "m/1"}};
    stems[1].loudness = -12.5;
    db->setStems(id, stems);
    auto got = db->stems(id);
    REQUIRE(got.size() == 2);
    CHECK_FALSE(got[0].loudness);
    CHECK(*got[1].loudness == doctest::Approx(-12.5));
    db->setStemLoudness(id, "vocals", kSilentLoudness);
    CHECK(*db->stems(id)[0].loudness == kSilentLoudness);
}

TEST_CASE("LibraryDb stores each stem's features, and drops them with the stem")
{
    sinter::test::TempDir dir("db_features");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    std::vector<StemRecord> stems{{"vocals", "v.flac", 1.0f, "m/1"}, {"drums", "d.flac", 0.5f, "m/1"}};
    stems[1].features = sinter::analysis::FeatureFrames{0.5f, std::vector<float>(3 * sinter::analysis::kFeatureBands, 0.25f), "f/1"};
    db->setStems(id, stems);
    auto got = db->stems(id);
    REQUIRE(got.size() == 2);
    CHECK_FALSE(got[0].features);
    REQUIRE(got[1].features);
    CHECK(got[1].features->frames() == 3);
    CHECK(got[1].features->hopSeconds == 0.5f);
    CHECK(got[1].features->power == stems[1].features->power);
    CHECK(got[1].features->version == "f/1");

    sinter::analysis::FeatureFrames vocals{0.5f, std::vector<float>(sinter::analysis::kFeatureBands, 0.0f), "f/2"};
    vocals.power[2] = 1.5f;
    db->setStemFeatures(id, "vocals", vocals);
    db->setStemFeatures(id, "vocals", vocals);  // replaces
    got = db->stems(id);
    REQUIRE(got[0].features);
    CHECK(got[0].features->power == vocals.power);
    CHECK(got[0].features->version == "f/2");

    vocals.power.pop_back();  // not whole frames
    CHECK_THROWS(db->setStemFeatures(id, "vocals", vocals));

    db->setStems(id, {{"vocals", "v.flac", 1.0f, "m/2"}});  // new stems: old features go
    got = db->stems(id);
    REQUIRE(got.size() == 1);
    CHECK_FALSE(got[0].features);
}

TEST_CASE("LibraryDb stores each stem's suggested role, and drops it with the stem")
{
    sinter::test::TempDir dir("db_roles");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    std::vector<StemRecord> stems{{"vocals", "v.flac", 1.0f, "m/1"}, {"other", "o.flac", 1.0f, "m/1"}};
    stems[0].suggestedRole = RoleSuggestion{Role::Lead, "r/1"};
    db->setStems(id, stems);
    auto got = db->stems(id);
    REQUIRE(got.size() == 2);
    CHECK(got[0].suggestedRole == stems[0].suggestedRole);
    CHECK_FALSE(got[1].suggestedRole);

    db->setStemRole(id, "other", {Role::Texture, "r/1"});
    db->setStemRole(id, "other", {Role::Lead, "r/2"});  // replaces
    got = db->stems(id);
    REQUIRE(got[1].suggestedRole);
    CHECK(got[1].suggestedRole->role == Role::Lead);
    CHECK(got[1].suggestedRole->version == "r/2");
    CHECK_THROWS(db->setStemRole(id, "piano", {Role::Lead, "r/1"}));  // no such stem

    db->setStems(id, {{"vocals", "v.flac", 1.0f, "m/2"}});  // new stems: old suggestions go
    got = db->stems(id);
    REQUIRE(got.size() == 1);
    CHECK_FALSE(got[0].suggestedRole);
}

TEST_CASE("LibraryDb stores the user's roles with the manual fixes, and keeps them across a new split")
{
    sinter::test::TempDir dir("db_user_roles");
    std::string error;
    auto db = LibraryDb::open(dir.path() / "library.db", error);
    REQUIRE_MESSAGE(db != nullptr, error);
    const auto id = db->saveSong(song("aa", "a.mp3"));
    db->setStems(id, {{"vocals", "v.flac", 1.0f, "m/1"}, {"other", "o.flac", 1.0f, "m/1"}});

    Overrides o;  // roles alone are a fix too
    o.setRole("other", Role::Lead);
    o.setRole("vocals", Role::Texture);
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);

    o.setRole("vocals", std::nullopt);  // fewer: no old rows left behind
    o.key = 3;
    db->setOverrides(id, o);
    CHECK(db->overrides(id) == o);

    db->setStems(id, {{"vocals", "v.flac", 1.0f, "m/2"}, {"other", "o.flac", 1.0f, "m/2"}});  // re-split
    CHECK(db->overrides(id) == o);

    db->setOverrides(id, Overrides{});  // reset
    CHECK(db->overrides(id).empty());
}
