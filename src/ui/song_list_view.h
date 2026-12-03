#pragma once

// SongListView: a searchable list of songs under headings that fold: the search box, the Sort key
// and the scrolling. What a row shows is up to the screen.

#include "library/song_list.h"
#include "ui/hardware.h"

#include <array>
#include <functional>
#include <set>
#include <span>
#include <string>

namespace sinter::ui {

constexpr Rgb kFitGood = 0x46c45a, kFitFair = 0xf0b429, kFitPoor = 0xe5452f;  // the fit lights

class SongListView {
public:
    static constexpr float kRowHeight = 46.0f;

    // The search box and the Sort key, in a strip of this height. Call before anything else on the
    // page: the box gives up the keyboard when something else is clicked. Typing a letter or a
    // number takes it back.
    static constexpr float kBarHeight = 54.0f;
    // `match`: there is a main song, so the list can be sorted by how well songs fit it.
    void drawBar(Hardware& hw, float x, float y, float w, bool match);

    // The songs, in a well. `height`: of song i (kRowHeight, or more when open). `row` draws song
    // i in its box, which may be partly outside the well (cut off there, also for clicks).
    void drawList(Hardware& hw, const Box& well, std::span<const library::ListedSong> songs,
                  const std::function<float(size_t)>& height, const std::function<void(size_t, const Box&)>& row);

    // The light of a song that fits this well (ListedSong::fit); nothing when not known.
    static void fitLamp(Hardware& hw, const Box& b, double fit);

    bool searching() const { return search_[0] != '\0'; }

private:
    void followTyping();
    library::SongSort sort() const;  // what it is sorted by now

    std::array<char, 96> search_{};
    library::SongSort sort_ = library::SongSort::Newest;
    bool match_ = false;
    std::set<std::string> folded_;  // titles of folded groups
    float scroll_ = 0.0f;
    float grab_ = 0.0f;  // where in the scroll bar the mouse holds it
    bool focus_ = false;
    int frame_ = -2;  // the last one drawn: a gap means the page was just entered, ready to type
    char typed_ = '\0';  // pressed before the box had the keyboard
};

}  // namespace sinter::ui
