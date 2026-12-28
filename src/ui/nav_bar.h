#pragma once

// NavBar: the bottom row, the same on every page: the pages, undo, how a pad comes in, record and
// play. Also the keys that do the same (Ctrl 1 to 4, F1, Esc, Space, R, Ctrl Z, Ctrl Y).

#include "audio/mixer.h"
#include "session/app_settings.h"
#include "session/mix_session.h"
#include "ui/hardware.h"
#include "ui/notice.h"
#include "ui/pages.h"

#include <optional>

namespace sinter::ui {

class NavBar {
public:
    struct Context {
        session::MixSession& mix;
        Mixer& mixer;                          // records
        const session::AppSettings& settings;  // how to record
        Notice& notice;
        Page page = Page::Projects;  // shown now
        bool projectOpen = false;
        bool playing = false;
        bool typing = false;    // letters go to the page's search box: R does not record
        bool keepsEsc = false;  // the page uses Esc for something of its own now
    };
    struct Pressed {
        std::optional<Page> page;  // to go to; can be the one shown
        bool play = false;         // the mix was started
    };

    Pressed draw(Hardware& hw, const Context& c);         // after the page
    Pressed drawOnVisuals(Hardware& hw, const Context& c);  // only a way back and play

private:
    void useShortcuts(const Context& c, Pressed& pressed);
    void drawPages(Hardware& hw, const Context& c, Pressed& pressed);
    void drawChange(Hardware& hw, session::MixSession& mix, bool live);
    void drawPlay(Hardware& hw, const Context& c, Pressed& pressed);
    void togglePlay(const Context& c, Pressed& pressed);
    void toggleRecord(const Context& c);
    void undo(const Context& c);
    void redo(const Context& c);
    void sayRecorded(const Context& c);

    bool wasRecording_ = false;
    bool listOpen_ = false;  // a list was open in the last frame: Esc only closed it
};

}  // namespace sinter::ui
