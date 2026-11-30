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
    CHECK(db->saveSong(moved) == id);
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
