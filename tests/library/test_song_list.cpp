// Searching, sorting and grouping the song list.

#include "library/song_list.h"

#include <doctest/doctest.h>

#include <ctime>

using namespace sinter::library;

namespace {

constexpr std::int64_t kDay = 24 * 60 * 60;

std::int64_t noon()  // of a fixed day, local time
{
    std::tm t{};
    t.tm_year = 126;
    t.tm_mon = 5;
    t.tm_mday = 20;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    return static_cast<std::int64_t>(std::mktime(&t));
}

std::vector<std::string> titles(const std::vector<SongGroup>& groups)
{
    std::vector<std::string> out;
    for (const auto& g : groups) out.push_back(g.title);
    return out;
}

}  // namespace

TEST_CASE("song list: search finds names, keys and tempos")
{
    const ListedSong s{"Paper Planes (Live)", 0, 119.6, 19, false};  // A minor
    for (const char* q : {"", "  ", "paper", "PLANES", "ape", "planes live", "live paper", "a minor", "A Min", "120", "120 bpm", "paper minor"})
        CHECK_MESSAGE(matches(s, q), q);
    for (const char* q : {"minora", "e minor", "a major", "119", "20", "paper 99"}) CHECK_FALSE_MESSAGE(matches(s, q), q);
    CHECK_FALSE(matches({"Unknown"}, "major"));
}

TEST_CASE("song list: newest first, under dates")
{
    const std::int64_t now = noon();
    const std::vector<ListedSong> songs{{"old", now - 200 * kDay}, {"today early", now - 3600 * 11}, {"yesterday", now - kDay},
                                        {"today", now - 60},       {"unknown", 0},                   {"last month", now - 10 * kDay},
                                        {"importing", 0, 0.0, -1, true}};
    const auto groups = groupSongs(songs, SongSort::Newest, "", now);
    CHECK(titles(groups) == std::vector<std::string>{"Being added", "Today", "Last 7 days", "Last 30 days", "Older", "Date not known"});
    CHECK(groups[1].songs == std::vector<size_t>{3, 1});
    CHECK(titles(groupSongs(songs, SongSort::Newest, "yester", now)) == std::vector<std::string>{"Last 7 days"});
    CHECK(groupSongs(songs, SongSort::Newest, "nothing like it", now).empty());
    CHECK(addedText(now - 60, now) == "Today");
    CHECK(addedText(now - kDay, now) == "19 Jun");
    CHECK(addedText(now - 365 * kDay, now) == "20 Jun 2025");
    CHECK(addedText(0, now) == "");
}

TEST_CASE("song list: by name, tempo and key")
{
    const std::vector<ListedSong> songs{{"b", 1, 128.4, 0}, {"A", 1, 121.0, 19}, {"c", 1, 99.6, 14}, {"d", 1, 0.0, -1}, {"e", 1, 94.0, 9}};
    // keys: 0 C major, 19 A minor (same group), 14 G major, 9 E minor (same group as G)
    const auto name = groupSongs(songs, SongSort::Name, "", 5);
    REQUIRE(name.size() == 1);
    CHECK(name[0].songs == std::vector<size_t>{1, 0, 2, 3, 4});
    const auto tempo = groupSongs(songs, SongSort::Tempo, "", 5);
    CHECK(titles(tempo) == std::vector<std::string>{"90 to 99 BPM", "100 to 109 BPM", "120 to 129 BPM", "Tempo not found"});
    CHECK(tempo[2].songs == std::vector<size_t>{1, 0});
    const auto key = groupSongs(songs, SongSort::Key, "", 5);
    CHECK(titles(key) == std::vector<std::string>{"C major and A minor", "G major and E minor", "Key not found"});
    CHECK(key[0].songs == std::vector<size_t>{0, 1});
    CHECK(key[1].songs == std::vector<size_t>{2, 4});
}

TEST_CASE("song list: by match, the main song and then green, yellow, red")
{
    const std::vector<ListedSong> songs{{"red", 1, 100, 0, false, 0.2},       {"green", 1, 100, 0, false, 0.8}, {"unknown", 1},
                                        {"main", 1, 100, 0, false, -1, true}, {"greener", 1, 100, 0, false, 0.9},
                                        {"yellow", 1, 100, 0, false, 0.5}};
    const auto groups = groupSongs(songs, SongSort::Match, "", 5);
    CHECK(titles(groups) == std::vector<std::string>{"Main song", "Fits well", "Okay", "Hard to fit", "Match not known"});
    CHECK(groups[1].songs == std::vector<size_t>{4, 1});
}
