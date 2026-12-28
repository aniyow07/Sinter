#pragma once

// MixSession: the mix being made. Up to Mixer::kSlots slots, grouped by role (groove, low end,
// lead, texture), each a stem of any song, locked to the master song's tempo and key. Screens
// change the choices; update() makes the mixer follow: while playing, another song or stem is
// loaded and swapped in at the next bar line, another section lands on the next phrase line.

#include "analysis/fit_score.h"
#include "audio/exporter.h"
#include "audio/mixer.h"
#include "library/library.h"
#include "library/suggestions.h"
#include "project/project.h"
#include "session/part_lock.h"
#include "session/scene_chain.h"
#include "session/section_memory.h"
#include "session/undo_history.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <future>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sinter {
class Player;
}

namespace sinter::session {

class MixSession {
public:
    // A slot's index is its mixer slot; unused ones play silence.
    struct Slot {
        bool used = false;  // added, not removed
        library::Role role = library::Role::Groove;
        std::int64_t ticket = 0;  // song (0 = empty)
        int stem = 0;             // index into the song's stems
        int section = -1;         // index into its sections, -1 = the whole song
        float gain = 1.0f;
        bool mute = false;
        // What a project names here: follows the choices above; kept while its song is missing.
        project::Slot wanted;
    };
    struct SlotFit {
        analysis::FitScore score;
        bool pitched = true;  // false: key left out (drums)
    };

    // Starts with one empty slot per role. All must outlive it; `player` is paused when a mix starts.
    MixSession(Mixer& mixer, Player& player, const library::Library& library);

    void update();  // once per frame, after Library::update()

    // --- what the mix can use ---
    std::vector<const library::SongEntry*> songs() const;
    const library::SongEntry* song(std::int64_t ticket) const;  // nullptr: none, or not usable
    const library::SongEntry* songByHash(const std::string& hash) const;
    bool findsSections() const { return library_.findsSections(); }  // see Library

    // --- the project's songs ---
    // The songs chosen for the pads, in the order they were chosen. A song that a slot or the
    // master uses is always one of them. Some may be missing from the library.
    const std::vector<project::SongRef>& projectSongs() const { return projectSongs_; }
    bool inProject(const std::string& hash) const;
    void addSong(const library::SongEntry& song);  // chosen by the user: no guest any more
    // A guest came with a shuffle (session/shuffle.h). dropIdleGuests() takes out the ones that
    // nothing needs: no part plays, no scene has, and the mix does not follow.
    void addGuest(const library::SongEntry& song);  // nothing if the project has it
    void dropIdleGuests();
    // Its slots become empty too. False: it leads the mix, which has to stop first.
    bool dropSong(const std::string& hash);
    // Moves a song in front of another one (`before` empty: to the end).
    void moveSong(const std::string& hash, const std::string& before);

    // --- choices ---
    const library::SongEntry* master() const { return song(masterTicket_); }
    // The song the mix follows, or will: the first one chosen that is in the library.
    const library::SongEntry* lead() const;
    std::int64_t masterTicket() const { return masterTicket_; }
    void setMaster(std::int64_t ticket) { masterTicket_ = ticket; }  // while stopped

    // The key: the master's, or another song's (0: the master's), moved `keyShift` semitones.
    // Both may change while playing: every part moves at the next bar.
    static constexpr int kMostKeyShift = 6;
    std::int64_t keyTicket() const { return keyTicket_; }
    void setKeyTicket(std::int64_t ticket);
    int keyShift() const { return keyShift_; }
    void setKeyShift(int semitones);  // -6..6
    std::optional<int> mixKey() const;  // the key everything is in now (0..23), none if not known
    const std::array<Slot, Mixer::kSlots>& slots() const { return slots_; }
    const Slot& slot(int s) const { return slots_[static_cast<size_t>(s)]; }
    int usedSlots() const;
    bool anySlotFilled() const;
    void addSlot(library::Role role);  // the first free slot, empty, at full gain
    void removeSlot(int s);            // fades it out now if playing (Mixer::remove)
    void clearSlot(int s);             // empty; nothing is missing here any more
    void setSong(int s, std::int64_t ticket);  // with its first stem of the slot's role, if it has one
    void setPart(int s, const library::PartRef& part);
    void setStem(int s, int stem);
    void setSection(int s, int section);
    // Every part of this song that plays (or is on its way in) moves to this section together.
    void setSongSection(std::int64_t ticket, int section);
    int partsOf(std::int64_t ticket) const;  // the slots that play this song
    void setGain(int s, float gain);
    void setMute(int s, bool mute);
    int solo() const { return solo_; }
    void setSolo(int s);  // only this slot is heard; -1: none. For listening: not saved, not exported
    void songRemoved(std::int64_t ticket);  // its slots become empty (silent at the next bar line)
    std::vector<std::string> sectionLabels() const;  // of the songs in use
    void allToSection(const std::string& label);     // where a song has one: its first
    void allToWholeSongs();
    // The section a song's stem played last in this sitting (-1: the whole song, or not played).
    int lastSection(std::int64_t ticket, int stem) const { return sections_.recall(ticket, stem); }
    bool clicks() const { return clicks_; }
    void setClicks(bool on);
    bool matched() const { return matched_; }
    void setMatched(bool on);
    bool ducking() const { return ducking_; }
    void setDucking(bool on) { ducking_ = on; }
    std::uint32_t kills() const { return kills_; }  // dsp::KillEq bits; for playing, not saved
    void setKills(std::uint32_t killed);
    float djFilter() const { return djFilter_; }  // -1 low-pass .. 0 off .. 1 high-pass; for playing, not saved
    void setDjFilter(float position);
    int phraseBars() const { return phraseBars_; }
    void setPhraseBars(int bars);

    // --- scenes ---
    // A scene keeps the parts playing with their sections, volumes and mutes. Going to one changes
    // them all on one bar line while playing (as soon as every part is loaded), at once when stopped.
    bool hasScene(int n) const { return !scenes_[static_cast<size_t>(n)].slots.empty(); }
    bool saveScene(int n);  // false: nothing to keep
    void clearScene(int n);
    // `notBefore`: while playing, heard no earlier than this beat (a bar line).
    bool goToScene(int n, double notBefore = 0.0);  // false: it is empty
    int sceneNow() const;   // the scene the mix is set up as, or -1
    bool sceneWaiting() const { return scene_.holding || scene_.landing; }  // not heard yet
    // Scenes come in on the next bar, or after the vocal (session/vocal_end.h): a click waits for
    // the playing vocal's last word before a bar line, or its loop end.
    bool scenesAfterVocal() const { return afterVocal_; }
    void setScenesAfterVocal(bool on) { afterVocal_ = on; }
    // A vocal changed for another (a pad, a scene, a section) blends over this many beats,
    // ending on the bar it lands on (Mixer::setBlend); 0: the quick cut. Other parts always cut.
    double vocalBlend() const { return vocalBlend_; }
    void setVocalBlend(double beats) { vocalBlend_ = std::max(0.0, beats); }
    // For goToScene's `notBefore` on a click, from what plays now: after the vocal (the slot
    // `chosen` if it is one of the vocals playing, else the loudest), or 0 (the next bar).
    double sceneLandingBeat(int chosen = -1) const;
    // The scene coming next: one on its way in, or the chain's next. `beat`: when it is heard;
    // NaN while its parts load. nullopt: none.
    std::optional<SceneChain::Step> sceneComing() const;
    // What is changed next, before update(), is heard together as a scene is: on one bar line, once
    // all of it is loaded. Solo ends. False: not now, play() is loading.
    bool changeTogether();

    // Auto-play: the kept scenes in order, chain().bars() each, round and round if chain().loop().
    // Turns off when playing stops.
    SceneChain& chain() { return chain_; }
    const SceneChain& chain() const { return chain_; }
    bool startChain();  // false: no scene kept
    void stopChain() { chain_.stop(); }

    // --- how a pad's part comes in while playing ---
    enum class Change { Cut, Fade, Sweep };
    struct ChangeStyle {
        Change how = Change::Cut;
        int bars = 1;  // Cut: lands on a line of this many bars; else takes that long, from the next bar
        bool echoVocals = true;  // Cut: a vocal switched for another echoes out (Mixer::setEchoOut)
    };
    const ChangeStyle& changeStyle() const { return change_; }
    void setChangeStyle(ChangeStyle style);
    // `part` in place of what slot `from` plays (-1: in an empty slot `to`), as the change style
    // says. The slot that plays it now; -1: not possible now, then do it at once.
    int bringIn(int from, int to, const library::PartRef& part);
    bool takeOut(int s);  // false: not possible now
    bool leaving(int s) const { return leaving_[static_cast<size_t>(s)].on; }  // on its way out: counts as empty

    // --- parts of one kind together (one stem type: a column of pads) ---
    project::Sharing sharing(std::string_view stem) const;
    void setSharing(const project::Sharing& sharing);

    // Picks made while this is on wait, then land together on the next bar.
    void setHold(bool hold) { hold_ = hold; }

    // --- undo ---
    // Of songs, pads, sections, volumes, mutes and the song order. A change while the user drags
    // (`dragging`: the mouse button is down) becomes one step when they let go.
    bool canUndo() const { return undo_.canUndo(); }
    bool canRedo() const { return undo_.canRedo(); }
    void undo();
    void redo();
    void setDragging(bool dragging) { dragging_ = dragging; }

    // Guitar and piano columns: shown when wanted, and for a mix that uses one of them. When not
    // shown, a song split in 6 plays its full "other" (other, guitar and piano together).
    void setGuitarAndPiano(bool wanted) { guitarAndPiano_ = wanted; }
    bool sixColumns() const;

    // --- playing ---
    bool loading() const { return loading_.valid(); }  // play() is decoding
    bool slotChanging(int s) const;  // what it was set to is not heard yet
    bool slotLoading(int s) const { return playing_[static_cast<size_t>(s)].swap.valid(); }
    bool idle() const;  // silent, and nothing is being decoded
    void play();        // ignored without a master and a filled slot, or while loading
    void stop() { mixer_.stop(); }
    const std::string& error() const { return error_; }

    // --- help ---
    std::optional<SlotFit> fit(int s) const;  // against the master and the other unmuted slots
    const std::vector<library::Suggestion>& suggestions(int s);  // best parts; needs a master
    // What could play in place of slot s: the best section of every song's stem of the same kind,
    // best first. Needs a master.
    const std::vector<library::Suggestion>& columnFits(int s);

    // The mix as it is set up now; the caller sets fade, format, rate and folder. Needs a master.
    ExportJob exportJob(int bars) const;

    // --- projects ---
    project::Project capture() const;       // without a name
    void apply(const project::Project& p);  // only when idle()

private:
    // What the mixer has (or is loading) for a slot.
    struct Playing {
        std::int64_t ticket = 0;
        int stem = -1;
        int section = -1;
        bool joined = false;  // "other" with guitar and piano
        int keyVersion = 0;   // the key it was loaded for (MixSession::keyVersion_)
        // A swap being decoded; kept after the slot is removed (a future's destructor waits),
        // its result dropped when ready.
        std::future<std::optional<PartSource>> swap;
    };
    MixState state() const;
    bool canRestore(const MixState& state) const;
    void restore(const MixState& state);
    void applyMutes();
    void sendLevels();  // every slot's volume and mute to the mixer
    void followScene();
    void holdForBar(int scene, double notBefore);  // while playing; scene -1: none of the kept ones
    bool loaded(int s) const;  // the mixer has the part chosen, or none is
    struct Entering {  // a part on its way in
        bool on = false;
        bool known = false;  // `start` is
        double asked = 0.0, start = 0.0;
        int from = -1;
        ChangeStyle style;
    };
    struct Leaving {
        bool on = false;
        bool known = false;
        bool cleared = false;
        double end = 0.0;
    };
    void followMoves();
    void cancelMoves();
    bool canMove() const;
    void startLeaving(int s);
    struct Shared {
        bool thin = false;
        dsp::Turn turn;
    };
    std::array<Shared, Mixer::kSlots> sharedSlots() const;
    project::Scene sceneOf() const;  // the mix as it is set up now
    Slot& at(int s) { return slots_[static_cast<size_t>(s)]; }
    bool joins(const library::SongEntry& song, int stem) const;  // plays the full "other"
    void normalize(Slot& slot) const;
    void resolve();  // songs named by the project, once the library has them
    void keepInProject(const project::SongRef& song);
    void finishLoading();
    void followChoices(int s);
    SlotRequest request(const library::SongEntry& master, const library::SongEntry& song, const Slot& slot) const;
    SlotRequests requests(const library::SongEntry& master) const;

    Mixer& mixer_;
    Player& player_;
    const library::Library& library_;

    std::vector<project::SongRef> projectSongs_;
    std::set<std::string> guests_;  // hashes; also of guests that left, as undo brings them back
    std::int64_t masterTicket_ = 0;
    project::SongRef masterWanted_;  // as Slot::wanted
    std::int64_t keyTicket_ = 0;
    int keyShift_ = 0;
    int keyVersion_ = 0;  // one up with every key change: the parts load again
    std::array<Slot, Mixer::kSlots> slots_{};
    std::array<Playing, Mixer::kSlots> playing_{};
    bool clicks_ = true;
    bool matched_ = true;
    int phraseBars_ = 4;
    bool ducking_ = false;
    bool afterVocal_ = false;  // scenes come in after the vocal
    double vocalBlend_ = 1.0;  // beats
    std::uint32_t kills_ = 0;
    float djFilter_ = 0.0f;
    bool guitarAndPiano_ = false;
    int solo_ = -1;
    UndoHistory undo_;
    SectionMemory sections_;  // what each pad played last
    bool dragging_ = false;
    struct SceneChange {
        bool holding = false;  // its parts are being loaded
        bool landing = false;  // it is heard from `beat` on; until then the volumes wait
        double beat = 0.0;
        double notBefore = 0.0;  // holding: let go no earlier than the bar line before this beat
        int scene = -1;          // the one coming in; -1: none of the kept ones
    };
    std::array<bool, project::kScenes> keptScenes() const;
    void followChain();
    SceneChain chain_;
    bool wasPlaying_ = false;
    std::array<project::Scene, project::kScenes> scenes_;
    SceneChange scene_;
    ChangeStyle change_;
    std::array<Entering, Mixer::kSlots> entering_{};
    std::array<Leaving, Mixer::kSlots> leaving_{};
    std::vector<project::Sharing> sharing_;
    bool hold_ = false;
    std::future<Mixer::Setup> loading_;
    std::string error_;
    std::vector<library::Suggestion> suggestions_;
    std::vector<library::Suggestion> columnFits_;
    std::string columnFitsFor_;
    std::string suggestionsFor_;  // the slot and mix they were worked out for
};

}  // namespace sinter::session
