// Saved projects: the file format and the project folder.

#include "project/project.h"
#include "project/project_store.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <fstream>

using namespace sinter::project;
using sinter::test::TempDir;

namespace {

Project sample()
{
    Project p;
    p.name = "Friday \"mashup\" \xC3\xA9";  // e with an accent
    p.master = {"aaa", "Song A"};
    p.songs = {{"aaa", "Song A"}, {"ccc", "Song C"}};
    p.clicks = false;
    p.matched = false;
    p.phraseBars = 8;
    p.ducking = true;
    p.slots = {
        {"groove", {"aaa", "Song A"}, "drums", std::nullopt, 0.1f, true},
        {"lead", {"bbb", "Song B\\x"}, "vocals", SectionRef{"chorus", 61.23456789012345}, 1.3f, false},
        {"texture", {}, "", std::nullopt, 1.0f, false},
    };
    p.sharing = {{"vocals", true, 2}};
    p.scenes[2].slots = {{"lead", {"aaa", "Song A"}, "vocals", SectionRef{"verse", 3.5}, 0.5f, true}};
    return p;
}

ProjectStore store(const TempDir& dir)
{
    return ProjectStore(dir.path() / "projects", [](const std::filesystem::path& f) { return std::filesystem::remove(f); });
}

void write(const std::filesystem::path& file, const std::string& text)
{
    std::ofstream(file, std::ios::binary) << text;
}

}  // namespace

TEST_CASE("project: everything comes back after saving as text")
{
    std::string error;
    const auto back = fromJson(toJson(sample()), error);
    REQUIRE_MESSAGE(back, error);
    CHECK(*back == sample());
}

TEST_CASE("project: damaged, foreign and newer files are refused with a message")
{
    for (const std::string text : {"", "{", "[]", "{}", "{\"sinterProject\":1}", "{\"sinterProject\":1,\"slots\":[3]}",
                                   "{\"sinterProject\":\"x\",\"slots\":[]}", "{\"sinterProject\":99,\"slots\":[]}", "\xFF\xFE"}) {
        std::string error;
        CHECK_FALSE_MESSAGE(fromJson(text, error), text);
        CHECK_FALSE(error.empty());
    }
    const std::string whole = toJson(sample());
    for (size_t cut = 0; cut < whole.size(); cut += 7) {  // half a file, wherever it stops
        std::string error;
        CHECK_FALSE(fromJson(whole.substr(0, cut), error));
    }
}

TEST_CASE("project: odd values are brought back in range")
{
    std::string error;
    const auto p = fromJson("{\"sinterProject\":1,\"phraseBars\":5,\"slots\":[{\"gain\":99,\"mute\":\"x\"},{\"gain\":-1}]}", error);
    REQUIRE(p);
    CHECK(p->phraseBars == 4);
    CHECK(p->songs.empty());  // a file from before projects had songs
    const auto odd = fromJson("{\"sinterProject\":1,\"slots\":[],\"songs\":[3,{},{\"hash\":\"a\"},{\"hash\":\"a\"}]}", error);
    REQUIRE(odd);
    CHECK(odd->songs.size() == 1);
    REQUIRE(p->slots.size() == 2);
    CHECK(p->slots[0].gain == kMaxGain);
    CHECK_FALSE(p->slots[0].mute);
    CHECK(p->slots[1].gain == 0.0f);
}

TEST_CASE("project folder: create, load, save, list, rename, remove")
{
    TempDir dir("projects");
    auto s = store(dir);
    std::string error;
    CHECK(s.list().empty());  // the folder does not exist yet

    const auto file = s.create(sample(), error);
    REQUIRE_MESSAGE(file, error);
    CHECK(s.load(*file, error) == sample());

    Project changed = sample();
    changed.slots.pop_back();
    REQUIRE(s.save(*file, changed, error));
    CHECK(s.load(*file, error) == changed);

    const auto second = s.create(sample(), error);  // the same name: another file
    REQUIRE(second);
    CHECK(*second != *file);

    const auto renamed = s.rename(*file, "Slow one", error);
    REQUIRE_MESSAGE(renamed, error);
    CHECK_FALSE(std::filesystem::exists(*file));
    CHECK(renamed->filename() == "Slow one.sinter");
    CHECK(s.load(*renamed, error)->name == "Slow one");
    CHECK(s.load(*renamed, error)->slots == changed.slots);

    std::filesystem::last_write_time(*second, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    const auto entries = s.list();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].name == "Slow one");  // the last changed first
    CHECK(entries[0].parts == 2);

    REQUIRE(s.remove(*renamed, error));
    CHECK(s.list().size() == 1);
}

TEST_CASE("project folder: any name gives a file inside the folder")
{
    TempDir dir("project_names");
    auto s = store(dir);
    for (const std::string name : {"", "  ", "...", "../up", "a/b\\c:d*e?", "CON", "com1", "x.", "\xE6\x97\xA5\xE6\x9C\xAC"}) {
        Project p;
        p.name = name;
        std::string error;
        const auto file = s.create(p, error);
        REQUIRE_MESSAGE(file, name << ": " << error);
        CHECK_MESSAGE(file->parent_path() == dir.path() / "projects", name);
        CHECK_MESSAGE(s.load(*file, error), name);
    }
}

TEST_CASE("project folder: a damaged file is listed with its error and left alone")
{
    TempDir dir("project_damaged");
    auto s = store(dir);
    std::string error;
    REQUIRE(s.create(sample(), error));
    const auto bad = dir.path() / "projects" / "bad.sinter";
    write(bad, "{ half a fi");
    write(dir.path() / "projects" / "notes.txt", "not a project");
    const auto entries = s.list();
    REQUIRE(entries.size() == 2);
    const auto& broken = entries[0].file == bad ? entries[0] : entries[1];
    CHECK(broken.name == "bad");
    CHECK_FALSE(broken.error.empty());
    CHECK_FALSE(s.rename(bad, "new name", error));
    CHECK(std::filesystem::file_size(bad) == 11);
}

TEST_CASE("project folder: a save that fails keeps the saved project")
{
    TempDir dir("project_savefail");
    auto s = store(dir);
    std::string error;
    const auto file = s.create(sample(), error);
    REQUIRE(file);
    auto part = *file;
    part += ".part";
    std::filesystem::create_directory(part);  // in the way: the new text cannot be written
    Project changed = sample();
    changed.slots.clear();
    CHECK_FALSE(s.save(*file, changed, error));
    CHECK_FALSE(error.empty());
    CHECK(s.load(*file, error) == sample());
}
