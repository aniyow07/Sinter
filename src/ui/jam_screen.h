#pragma once

// JamScreen: the pad grid. Rows are songs, columns stems; a lit pad plays. Volume per column,
// section and mute of the part chosen last, play, tempo, key and the master song.

#include "session/app_settings.h"
#include "session/mix_session.h"
#include "session/project_session.h"
#include "ui/effect_keys.h"
#include "ui/hardware.h"

#include <string>

namespace sinter::ui {

// "verse", or "verse 2" for the second one of a song with several.
std::string sectionTitle(const library::SongEntry& song, int section);

class JamScreen {
public:
    enum class Action { None, Projects, Songs, Mix, Help };
    struct Heard {  // the beat being heard
        bool playing = false;
        double beat = 0.0;
        int beatsPerBar = 4;
    };

    struct Context {
        session::MixSession& mix;
        session::ProjectSession& projects;
        Mixer& mixer;  // records
        const session::AppSettings& settings;  // how to record
        Heard heard;
        dsp::HoldEffects::Held held;  // the effects playing now
    };

    Action draw(Hardware& hw, const Context& c);
    dsp::HoldEffects::Held heldEffects() const { return held_; }  // with the mouse, this frame

private:
    void drawScreen(Hardware& hw, const Context& c) const;
    void drawRecord(Hardware& hw, const Context& c);
    void toggleRecord(const Context& c);
    void togglePlay(const Context& c);
    void toggleMute(session::MixSession& mix);
    void toggleSolo(session::MixSession& mix);
    void useShortcuts(const Context& c);
    void drawReorder(Hardware& hw, session::MixSession& mix);
    void drawPads(Hardware& hw, session::MixSession& mix);
    // Suggest is on: what fits in place of the chosen part, from the whole library.
    const library::Suggestion* fitOf(session::MixSession& mix, std::int64_t song) const;
    void drawAlsoFits(Hardware& hw, session::MixSession& mix);
    void drawFaders(Hardware& hw, session::MixSession& mix);
    void drawSections(Hardware& hw, session::MixSession& mix);

    int chosen_ = -1;  // the slot the section and mute keys are about
    bool stack_ = false;  // a press adds to its column
    std::string removing_;  // hash of the song whose x was pressed once
    std::string note_;      // why a song could not be taken out
    bool suggest_ = false;
    double savedUntil_ = 0.0;  // the screen says where the recording went until then
    int firstRow_ = 0;
    std::string moving_;  // hash of the song whose name is dragged to another row
    dsp::HoldEffects::Held held_ = 0;
    int sectionPage_ = 0;
    int sectionsOf_ = -1;  // the chosen slot and song the section page belongs to
    std::int64_t sectionsSong_ = 0;
};

}  // namespace sinter::ui
