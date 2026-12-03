#pragma once

// Project: a saved mix. Songs are named by the hash of their audio, so a project outlives moved
// and renamed music files, and two projects can use the same song without copying it. Titles are
// only kept to tell the user which song is missing.

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sinter::project {

struct SongRef {
    std::string hash;   // SHA-256 of the decoded audio; empty: no song
    std::string title;
    bool operator==(const SongRef&) const = default;
};

// A section named by what it is and where it starts: indices change when sections are found again.
struct SectionRef {
    std::string label;
    double start = 0.0;  // seconds
    bool operator==(const SectionRef&) const = default;
};

struct Slot {
    std::string role;  // library::roleKey
    SongRef song;
    std::string stem;  // vocals, drums, ...
    std::optional<SectionRef> section;  // nullopt: the whole song
    float gain = 1.0f;
    bool mute = false;
    bool operator==(const Slot&) const = default;
};

// A moment of the mix to come back to: the parts that play, each with its section and volume.
struct Scene {
    std::vector<Slot> slots;  // only filled ones; none: the scene is empty
    bool operator==(const Scene&) const = default;
};

// How several parts of one kind (a column of pads) share the room.
struct Sharing {
    std::string stem;
    bool split = false;  // all but the first song's part give up their lows
    int turnBars = 0;    // they take turns, this many bars each; 0: all at once
    bool operator==(const Sharing&) const = default;
};

inline constexpr int kScenes = 8;

struct Project {
    std::string name;
    SongRef master;
    std::vector<SongRef> songs;  // chosen for this project (older files: none; see MixSession)
    std::vector<Slot> slots;
    std::array<Scene, kScenes> scenes;
    std::vector<Sharing> sharing;  // only kinds with something on
    bool clicks = true;
    bool matched = true;
    int phraseBars = 4;
    bool ducking = false;  // the other parts dip on every kick
    bool operator==(const Project&) const = default;
};

inline constexpr int kFormatVersion = 1;
inline constexpr float kMaxGain = 1.5f;

std::string toJson(const Project& project);

// nullopt + a message for the user if the text is not a project this version can read.
std::optional<Project> fromJson(std::string_view text, std::string& error);

}  // namespace sinter::project
