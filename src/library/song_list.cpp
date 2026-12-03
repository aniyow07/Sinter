#include "library/song_list.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "library/suggestions.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <numeric>

namespace sinter::library {

namespace {

std::string lower(std::string_view text)  // ASCII letters only
{
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::vector<std::string> words(std::string_view text)
{
    std::vector<std::string> out(1);
    for (const char c : lower(text)) {
        if (std::string_view(" -_()[].,").find(c) == std::string_view::npos) out.back() += c;
        else if (!out.back().empty()) out.emplace_back();
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

std::tm local(std::int64_t seconds)
{
    const auto t = static_cast<std::time_t>(seconds);
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

long long day(std::int64_t seconds)  // local calendar days, counted
{
    const std::tm t = local(seconds);
    const std::chrono::year_month_day d{std::chrono::year(t.tm_year + 1900), std::chrono::month(static_cast<unsigned>(t.tm_mon + 1)),
                                        std::chrono::day(static_cast<unsigned>(t.tm_mday))};
    return std::chrono::sys_days(d).time_since_epoch().count();
}

std::string bpmText(double bpm)
{
    return std::to_string(std::lround(bpm));
}

int fifthsPosition(int key)  // 0 = C major and A minor, 1 = G major and E minor, ...
{
    const int major = (key / 2 + (key % 2 ? 3 : 0)) % 12;
    return major * 7 % 12;
}

struct Place {  // where a song goes: groups by `group`, then by `within`, then by name
    long long group = 0;
    double within = 0.0;
    std::string title;
};

Place place(const ListedSong& s, SongSort sort, long long today)
{
    if (s.working) return {-1, 0.0, "Being added"};
    switch (sort) {
    case SongSort::Name: return {};
    case SongSort::Newest: {
        if (s.addedAt == 0) return {9, 0.0, "Date not known"};
        const long long age = today - day(s.addedAt);
        const double within = -static_cast<double>(s.addedAt);
        if (age <= 0) return {0, within, "Today"};
        if (age < 7) return {1, within, "Last 7 days"};
        if (age < 30) return {2, within, "Last 30 days"};
        return {3, within, "Older"};
    }
    case SongSort::Tempo: {
        if (s.bpm <= 0.0) return {1000, 0.0, "Tempo not found"};
        const long long ten = std::lround(s.bpm) / 10 * 10;
        return {ten, s.bpm, std::to_string(ten) + " to " + std::to_string(ten + 9) + " BPM"};
    }
    case SongSort::Key: {
        if (s.key < 0) return {1000, 0.0, "Key not found"};
        const int position = fifthsPosition(s.key), major = position * 7 % 12;
        return {position, static_cast<double>(s.key % 2),
                analysis::keyName(major * 2) + " and " + analysis::keyName((major + 9) % 12 * 2 + 1)};
    }
    case SongSort::Match:
        if (s.main) return {0, 0.0, "Main song"};
        if (s.fit < 0.0) return {4, 0.0, "Match not known"};
        if (s.fit >= kFitsWell) return {1, -s.fit, "Fits well"};
        if (s.fit >= kFitsOkay) return {2, -s.fit, "Okay"};
        return {3, -s.fit, "Hard to fit"};
    }
    return {};
}

}  // namespace

ListedSong listed(const SongEntry& song)
{
    ListedSong s;
    s.title = song.title;
    s.addedAt = song.addedAt;
    if (song.beats) s.bpm = analysis::medianBpm(song.beats->beats);
    if (song.key) s.key = song.key->key;
    s.working = song.state != SongEntry::State::Ready;
    return s;
}

ListedSong listed(const SongEntry& song, const SongEntry* lead)
{
    ListedSong s = listed(song);
    s.main = lead && &song == lead;
    if (lead && !s.main && mixable(*lead) && mixable(song)) s.fit = songFit(song, *lead);
    return s;
}

bool matches(const ListedSong& song, std::string_view search)
{
    const auto wanted = words(search);
    if (wanted.empty()) return true;
    const std::string key = song.key >= 0 ? lower(analysis::keyName(song.key)) : "";
    const std::string bpm = song.bpm > 0.0 ? bpmText(song.bpm) + " bpm" : "";
    std::string whole = wanted[0];
    for (size_t i = 1; i < wanted.size(); ++i) whole += " " + wanted[i];
    if (lower(song.title).find(whole) != std::string::npos || key.starts_with(whole) || bpm.starts_with(whole)) return true;
    const auto have = words(song.title + " " + key + " " + bpm);
    return std::all_of(wanted.begin(), wanted.end(), [&](const auto& w) {
        return std::any_of(have.begin(), have.end(), [&](const auto& h) { return h.starts_with(w); });
    });
}

std::vector<SongGroup> groupSongs(std::span<const ListedSong> songs, SongSort sort, std::string_view search, std::int64_t now)
{
    const long long today = day(now);
    std::vector<Place> places;
    for (const auto& s : songs) places.push_back(place(s, sort, today));
    std::vector<std::string> names;
    for (const auto& s : songs) names.push_back(lower(s.title));
    std::vector<size_t> order(songs.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::erase_if(order, [&](size_t i) { return !matches(songs[i], search); });
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (places[a].group != places[b].group) return places[a].group < places[b].group;
        if (places[a].within != places[b].within) return places[a].within < places[b].within;
        return names[a] < names[b];
    });
    std::vector<SongGroup> groups;
    for (const size_t i : order) {
        if (groups.empty() || places[groups.back().songs.back()].group != places[i].group) groups.push_back({places[i].title, {}});
        groups.back().songs.push_back(i);
    }
    return groups;
}

std::string addedText(std::int64_t addedAt, std::int64_t now)
{
    if (addedAt == 0) return "";
    if (day(addedAt) == day(now)) return "Today";
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const std::tm t = local(addedAt);
    std::string text = std::to_string(t.tm_mday) + " " + kMonths[t.tm_mon];
    if (t.tm_year != local(now).tm_year) text += " " + std::to_string(t.tm_year + 1900);
    return text;
}

}  // namespace sinter::library
