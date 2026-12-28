#pragma once

// JamScreen: the pad grid. Rows are songs, columns stems; a lit pad plays. Volume per column,
// section and mute of the part chosen last, tempo, key and the master song.

#include "session/mix_session.h"
#include "session/project_session.h"
#include "session/shuffle.h"
#include "ui/effect_keys.h"
#include "ui/hardware.h"
#include "ui/notice.h"
#include "ui/now_playing.h"

#include <span>
#include <string>

namespace sinter::ui {

// "verse", or "verse 2" for the second one of a song with several.
std::string sectionTitle(const library::SongEntry& song, int section);

class JamScreen {
public:
    enum class Action { None, Songs };  // Songs: choose some first

    struct Context {
        session::MixSession& mix;
        session::ProjectSession& projects;
        Mixer& mixer;
        Heard heard;
        EffectControls& effects;
        dsp::HoldEffects::Held held;  // the effects playing now
        std::span<const float> levels;  // each slot's, falling slowly
        Notice& notice;
    };

    Action draw(Hardware& hw, const Context& c);
    dsp::HoldEffects::Held heldEffects() const { return held_; }  // with the mouse, this frame

private:
    void drawScreen(Hardware& hw, const Context& c) const;
    void toggleMute(session::MixSession& mix);
    void toggleSolo(session::MixSession& mix);
    void shuffle(const Context& c);
    void drawShuffle(Hardware& hw, const Context& c);
    void drawColumnNames(Hardware& hw, const session::MixSession& mix);  // each with its lock
    void useShortcuts(const Context& c);
    void drawReorder(Hardware& hw, session::MixSession& mix);
    void drawPads(Hardware& hw, const Context& c);
    void drawEmpty(Hardware& hw, const Context& c);
    void drawHeaderKeys(Hardware& hw, const Context& c);
    // Suggest is on: what fits in place of the chosen part, from the whole library.
    const library::Suggestion* fitOf(session::MixSession& mix, std::int64_t song) const;
    void drawAlsoFits(Hardware& hw, session::MixSession& mix);
    void drawTone(Hardware& hw, session::MixSession& mix);
    void drawFilterKnob(Hardware& hw, session::MixSession& mix, const Box& box);
    void drawFaders(Hardware& hw, const Context& c);
    void drawScenes(Hardware& hw, const Context& c);
    void drawTogether(Hardware& hw, session::MixSession& mix, const Box& key);
    void drawSections(Hardware& hw, const Context& c);

    int chosen_ = -1;  // the slot the section and mute keys are about
    bool stack_ = false;  // a press adds to its column
    bool suggest_ = false;
    bool songsWanted_ = false;  // the empty page's key was pressed
    int firstRow_ = 0;
    session::Shuffle shuffle_{std::random_device{}()};
    session::Shuffle::Columns locked_;  // a shuffle leaves these as they are
    std::string moving_;  // hash of the song whose name is dragged to another row
    dsp::HoldEffects::Held held_ = 0;
};

}  // namespace sinter::ui
