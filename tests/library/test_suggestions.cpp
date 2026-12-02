// Suggestions: ranking the library's parts for a mix, on made-up songs.

#include "library/suggestions.h"

#include <doctest/doctest.h>

#include <chrono>
#include <vector>

using namespace sinter;
using namespace sinter::library;

namespace {

constexpr double kSeconds = 240.0;

// A stem whose power is all in one band (4 minutes, 0.5 s frames); louder from 60 s to 120 s.
StemRecord stem(const std::string& type, int band)
{
    StemRecord r;
    r.type = type;
    analysis::FeatureFrames f;
    f.version = analysis::kFeatureVersion;
    const int frames = static_cast<int>(kSeconds / f.hopSeconds);
    f.power.assign(static_cast<size_t>(frames) * analysis::kFeatureBands, 0.0f);
    for (int i = 0; i < frames; ++i)
        f.power[static_cast<size_t>(i) * analysis::kFeatureBands + static_cast<size_t>(band)] =
            i >= 120 && i < 240 ? 0.04f : 0.01f;
    r.features = f;
    return r;
}

// A ready song at `bpm` in `key`, with a vocal (mids), bass (low) and drum (wide) stem and three sections.
SongEntry song(std::int64_t ticket, double bpm, int key, int vocalBand = 3)
{
    SongEntry e;
    e.ticket = ticket;
    e.state = SongEntry::State::Ready;
    e.title = "song " + std::to_string(ticket);
    e.durationSeconds = kSeconds;
    BeatRecord beats;
    for (double t = 0.0; t < kSeconds; t += 60.0 / bpm) beats.beats.push_back(t);
    beats.downbeats = {0};
    e.beats = beats;
    KeyRecord k;
    k.key = key;
    k.confidence = 0.9f;
    e.key = k;
    e.stems = {stem("vocals", vocalBand), stem("bass", 1), stem("drums", 6)};
    e.sections = {{0, 15, 0.0, 60.0, "verse"}, {15, 30, 60.0, 120.0, "chorus"}, {30, 60, 120.0, kSeconds, "verse"}};
    return e;
}

}  // namespace

TEST_CASE("suggestions: best first, one per stem, playing stems left out")
{
    std::vector<SongEntry> songs{song(1, 120.0, 0), song(2, 121.0, 0), song(3, 150.0, 12)};
    const std::vector<PartRef> mix{{1, 1, -1}};  // song 1's bass plays
    const auto list = suggest(songs, songs[0], mix, mix, 20);
    REQUIRE(list.size() == 8);  // 9 stems minus the one playing
    for (size_t i = 1; i < list.size(); ++i) CHECK(list[i - 1].score.total >= list[i].score.total);
    for (const auto& s : list) CHECK_FALSE((s.part.ticket == 1 && s.part.stem == 1));
    // The far song (150 BPM, F#) ranks below the close ones; another bass on top of the bass ranks low.
    CHECK(list.front().part.ticket != 3);
    const auto rankOf = [&](std::int64_t ticket, int stemIndex) {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].part.ticket == ticket && list[i].part.stem == stemIndex) return static_cast<int>(i);
        return -1;
    };
    CHECK(rankOf(2, 0) < rankOf(2, 1));  // song 2's vocals above its bass
    CHECK(suggest(songs, songs[0], mix, mix, 3).size() == 3);
}

TEST_CASE("suggestions: a part in a free band beats one in a crowded band")
{
    std::vector<SongEntry> songs{song(1, 120.0, 0), song(2, 120.0, 0, 3), song(3, 120.0, 0, 5)};
    // Mids are taken by song 1's vocals: song 3's vocals (upper mids) fit better than song 2's.
    const std::vector<PartRef> mix{{1, 0, -1}};
    const auto list = suggest(songs, songs[0], mix, mix, 20);
    double vocals2 = 0.0, vocals3 = 0.0;
    for (const auto& s : list) {
        if (s.part.ticket == 2 && s.part.stem == 0) vocals2 = s.score.total;
        if (s.part.ticket == 3 && s.part.stem == 0) vocals3 = s.score.total;
    }
    CHECK(vocals3 > vocals2);
}

TEST_CASE("suggestions: the matching section wins, and non-ready songs are skipped")
{
    std::vector<SongEntry> songs{song(1, 120.0, 0), song(2, 120.0, 0)};
    songs.push_back(song(3, 120.0, 0));
    songs.back().state = SongEntry::State::Splitting;
    const std::vector<PartRef> chorus{{1, 2, 1}};  // song 1's drums in its chorus (loud)
    const auto list = suggest(songs, songs[0], chorus, chorus, 20);
    for (const auto& s : list) {
        CHECK(s.part.ticket != 3);
        if (s.part.ticket == 2) CHECK(s.part.section == 1);  // its chorus: the same intensity
    }
}

TEST_CASE("suggestions: 200 songs rank fast")
{
    std::vector<SongEntry> songs;
    for (int i = 0; i < 200; ++i) {
        songs.push_back(song(i + 1, 80.0 + i % 80, i % 24, i % 8));
        auto& sections = songs.back().sections;  // about 10 sections, like real songs
        sections.clear();
        for (int s = 0; s < 10; ++s) sections.push_back({s * 6, (s + 1) * 6, s * 24.0, (s + 1) * 24.0, "verse"});
    }
    const std::vector<PartRef> mix{{1, 0, -1}, {2, 1, 3}, {3, 2, -1}};
    const auto start = std::chrono::steady_clock::now();
    const auto list = suggest(songs, songs[0], mix, mix, 5);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    MESSAGE("200 songs: ", ms, " ms");
    CHECK(list.size() == 5);
#ifdef NDEBUG
    CHECK(ms < 100.0);
#endif
}

TEST_CASE("suggestions: parts of the slot's role come first, the others after them")
{
    std::vector<SongEntry> songs{song(1, 120.0, 0), song(2, 120.0, 0), song(3, 150.0, 12)};
    songs[2].roles = {Role::Lead, Role::LowEnd, Role::Lead};  // song 3's drums made a lead by hand
    const std::vector<PartRef> mix{{1, 1, -1}};
    const auto list = suggest(songs, songs[0], mix, mix, 20, Role::Lead);
    REQUIRE(list.size() == 8);
    // Leads: the vocals of songs 1-3 (songs 1, 2 have no roles yet: by type) and song 3's drums.
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& p = list[i].part;
        const bool lead = p.stem == 0 || (p.ticket == 3 && p.stem == 2);
        INFO("rank " << i);
        CHECK(list[i].roleMatch == lead);
        CHECK(list[i].roleMatch == (i < 4));
    }
    for (size_t i = 1; i < list.size(); ++i)
        if (list[i - 1].roleMatch == list[i].roleMatch) CHECK(list[i - 1].score.total >= list[i].score.total);
    // Without a role nothing is marked and the order is by fit alone.
    for (const auto& s : suggest(songs, songs[0], mix, mix, 20)) CHECK_FALSE(s.roleMatch);
    CHECK(stemRole(songs[0], 2) == Role::Groove);
    CHECK(stemRole(songs[2], 2) == Role::Lead);
}
