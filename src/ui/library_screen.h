#pragma once

// LibraryScreen: every song: listen to its stems, fix its tempo, Beat 1 and key, split it in 6,
// delete it, and add more. Section editing is only in the debug panel.

#include "audio/player.h"
#include "library/library.h"
#include "session/mix_session.h"
#include "ui/hardware.h"
#include "ui/song_list_view.h"

#include <cstdint>
#include <string>

namespace sinter::ui {

class LibraryScreen {
public:
    enum class Action { None, Back, Import };
    struct Context {
        library::Library& library;
        session::MixSession& mix;
        Player& player;
        bool playing = false;    // the mix
        bool exporting = false;  // an export reads stem files
    };
    Action draw(Hardware& hw, const Context& c);

private:
    enum class Open { None, Fix, More, Delete };
    void drawRow(Hardware& hw, const Context& c, const library::SongEntry& song, const Box& b, std::int64_t now);
    void drawStems(Hardware& hw, const Context& c, const library::SongEntry& song, float y);
    void drawFix(Hardware& hw, const Context& c, const library::SongEntry& song, float y);
    void drawMore(Hardware& hw, const Context& c, const library::SongEntry& song, float y);
    void listen(const Context& c, const library::SongEntry& song, int stem);
    void hush(const Context& c);

    SongListView list_;
    Open open_ = Open::None;  // what the open song shows instead of its stems
    std::int64_t song_ = 0;   // the open song, 0: none
    std::int64_t heardSong_ = 0;  // what is listened to
    int heardStem_ = -1;
    bool start_ = false;  // play as soon as it is loaded
    std::string note_;    // what is heard, or why not
};

}  // namespace sinter::ui
