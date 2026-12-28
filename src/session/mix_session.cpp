#include "session/mix_session.h"

#include "analysis/beat_tracker.h"
#include "audio/player.h"
#include "library/fit_part.h"
#include "library/stem_cache.h"
#include "session/vocal_end.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <limits>
#include <utility>

namespace sinter::session {

namespace {

constexpr double kSectionSlack = 8.0;  // seconds a section's start may have moved since a project was saved

bool usable(const library::SongEntry& song)
{
    return song.state == library::SongEntry::State::Ready && !song.removing && song.beats &&
           song.beats->beats.size() >= 2 && !song.stems.empty();
}

int findSection(const library::SongEntry& song, const std::optional<project::SectionRef>& wanted)
{
    int best = -1;
    double bestDistance = kSectionSlack;
    if (!wanted) return best;
    for (int i = 0; i < static_cast<int>(song.sections.size()); ++i) {
        const auto& section = song.sections[static_cast<size_t>(i)];
        const double distance = std::abs(section.start - wanted->start);
        if (section.label == wanted->label && distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

template <typename T>
bool ready(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

}  // namespace

MixSession::MixSession(Mixer& mixer, Player& player, const library::Library& library)
    : mixer_(mixer), player_(player), library_(library)
{
    for (const library::Role role : library::kRoles) addSlot(role);
    undo_.restart(state());
}

std::vector<const library::SongEntry*> MixSession::songs() const
{
    std::vector<const library::SongEntry*> list;
    for (const auto& s : library_.songs())
        if (usable(s)) list.push_back(&s);
    return list;
}

const library::SongEntry* MixSession::song(std::int64_t ticket) const
{
    if (ticket == 0) return nullptr;
    for (const auto& s : library_.songs())
        if (s.ticket == ticket && usable(s)) return &s;
    return nullptr;
}

const library::SongEntry* MixSession::songByHash(const std::string& hash) const
{
    if (hash.empty()) return nullptr;
    for (const auto& s : library_.songs())
        if (s.hash == hash && usable(s)) return &s;
    return nullptr;
}

const library::SongEntry* MixSession::lead() const
{
    const library::SongEntry* found = master();
    for (const auto& s : projectSongs_)
        if (!found) found = songByHash(s.hash);
    return found;
}

bool MixSession::inProject(const std::string& hash) const
{
    return std::any_of(projectSongs_.begin(), projectSongs_.end(), [&](const auto& s) { return s.hash == hash; });
}

void MixSession::keepInProject(const project::SongRef& song)
{
    if (!song.hash.empty() && !inProject(song.hash)) projectSongs_.push_back(song);
}

void MixSession::addSong(const library::SongEntry& song)
{
    keepInProject({song.hash, song.title});
    guests_.erase(song.hash);
}

void MixSession::addGuest(const library::SongEntry& song)
{
    if (song.hash.empty() || inProject(song.hash)) return;
    keepInProject({song.hash, song.title});
    guests_.insert(song.hash);
}

void MixSession::dropIdleGuests()
{
    resolve();  // the slots name the songs they play now
    const auto needed = [&](const std::string& hash) {
        const auto has = [&](const project::Slot& s) { return s.song.hash == hash; };
        const auto* keyFrom = song(keyTicket_);
        return masterWanted_.hash == hash || (keyFrom && keyFrom->hash == hash) ||
               std::any_of(slots_.begin(), slots_.end(), [&](const Slot& s) { return s.used && has(s.wanted); }) ||
               std::any_of(scenes_.begin(), scenes_.end(), [&](const auto& scene) { return std::any_of(scene.slots.begin(), scene.slots.end(), has); });
    };
    std::erase_if(projectSongs_, [&](const auto& s) { return guests_.contains(s.hash) && !needed(s.hash); });
}

bool MixSession::dropSong(const std::string& hash)
{
    if (hash.empty()) return true;
    const bool leads = masterWanted_.hash == hash;
    if (leads && !idle()) return false;
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (slot(s).used && slot(s).wanted.song.hash == hash) clearSlot(s);
    if (leads) {
        masterTicket_ = 0;
        masterWanted_ = {};
    }
    if (const auto* keyFrom = song(keyTicket_); keyFrom && keyFrom->hash == hash) setKeyTicket(0);
    std::erase_if(projectSongs_, [&](const auto& s) { return s.hash == hash; });
    return true;
}

void MixSession::moveSong(const std::string& hash, const std::string& before)
{
    const auto find = [&](const std::string& h) {
        return std::find_if(projectSongs_.begin(), projectSongs_.end(), [&](const auto& s) { return s.hash == h; });
    };
    const auto from = find(hash);
    if (from == projectSongs_.end() || hash == before) return;
    guests_.erase(hash);  // given a place by hand
    const project::SongRef moved = *from;
    projectSongs_.erase(from);
    projectSongs_.insert(before.empty() ? projectSongs_.end() : find(before), moved);
}

int MixSession::usedSlots() const
{
    return static_cast<int>(std::count_if(slots_.begin(), slots_.end(), [](const Slot& s) { return s.used; }));
}

bool MixSession::anySlotFilled() const
{
    return std::any_of(slots_.begin(), slots_.end(), [&](const Slot& s) { return s.used && song(s.ticket) != nullptr; });
}

void MixSession::addSlot(library::Role role)
{
    for (int s = 0; s < Mixer::kSlots; ++s) {
        if (slot(s).used || slotLoading(s)) continue;  // a removed slot still decoding stays out
        Slot fresh;
        fresh.used = true;
        fresh.role = role;
        at(s) = fresh;
        playing_[static_cast<size_t>(s)] = {};
        if (!sceneWaiting()) mixer_.setGain(s, fresh.gain);
        applyMutes();
        return;
    }
}

void MixSession::removeSlot(int s)
{
    if (mixer_.playing()) mixer_.remove(s);  // fades out now and frees the part
    at(s) = {};
    auto& playing = playing_[static_cast<size_t>(s)];
    playing.ticket = 0;
    playing.stem = -1;
    playing.section = -1;
    playing.joined = false;
}

void MixSession::clearSlot(int s)
{
    at(s).ticket = 0;
    at(s).section = -1;
    at(s).wanted = {};
}

void MixSession::setSong(int s, std::int64_t ticket)
{
    const auto* chosen = song(ticket);
    if (!chosen) return;
    auto& slot = at(s);
    if (slot.ticket != ticket) {
        slot.section = -1;  // another song's sections
        for (int i = 0; i < static_cast<int>(chosen->stems.size()); ++i)
            if (library::stemRole(*chosen, i) == slot.role) {
                slot.stem = i;
                break;
            }
    }
    slot.ticket = ticket;
    normalize(slot);
}

void MixSession::setPart(int s, const library::PartRef& part)
{
    auto& slot = at(s);
    slot.ticket = part.ticket;
    slot.stem = part.stem;
    slot.section = part.section;
    normalize(slot);
}

void MixSession::setStem(int s, int stem)
{
    at(s).stem = stem;
    normalize(at(s));
}

void MixSession::setSection(int s, int section)
{
    at(s).section = section;
    normalize(at(s));
}

void MixSession::setSongSection(std::int64_t ticket, int section)
{
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (slot(s).used && !leaving(s) && ticket != 0 && slot(s).ticket == ticket) setSection(s, section);
}

int MixSession::partsOf(std::int64_t ticket) const
{
    int count = 0;
    for (int s = 0; s < Mixer::kSlots; ++s) count += slot(s).used && !leaving(s) && ticket != 0 && slot(s).ticket == ticket ? 1 : 0;
    return count;
}

void MixSession::setGain(int s, float gain)
{
    at(s).gain = gain;
    if (!sceneWaiting()) mixer_.setGain(s, gain);
}

void MixSession::setMute(int s, bool mute)
{
    at(s).mute = mute;
    applyMutes();
}

void MixSession::setSolo(int s)
{
    if (s == solo_) return;
    solo_ = s;
    applyMutes();
}

void MixSession::sendLevels()
{
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (slot(s).used) mixer_.setGain(s, slot(s).gain);
    applyMutes();
}

void MixSession::applyMutes()
{
    if (sceneWaiting()) return;  // they come with the scene
    for (int s = 0; s < Mixer::kSlots; ++s) mixer_.setMute(s, slot(s).mute || (solo_ >= 0 && s != solo_));
}

MixState MixSession::state() const
{
    MixState now;
    for (size_t s = 0; s < slots_.size(); ++s) {
        const auto& slot = slots_[s];
        if (!slot.used) continue;
        project::Slot kept = leaving(static_cast<int>(s)) ? project::Slot{} : slot.wanted;
        kept.role = library::roleKey(slot.role);
        kept.gain = slot.gain;
        kept.mute = slot.mute;
        now.slots[s] = std::move(kept);
    }
    now.master = masterWanted_;
    now.songs = projectSongs_;
    now.scenes = scenes_;
    now.sharing = sharing_;
    return now;
}

// A slot that was removed while its part was decoding is busy until that ends.
bool MixSession::canRestore(const MixState& state) const
{
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (state.slots[static_cast<size_t>(s)] && !slot(s).used && slotLoading(s)) return false;
    return true;
}

void MixSession::restore(const MixState& state)
{
    cancelMoves();
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto& wanted = state.slots[static_cast<size_t>(s)];
        if (!wanted) {
            if (slot(s).used) removeSlot(s);
            continue;
        }
        if (!slot(s).used) playing_[static_cast<size_t>(s)] = {};
        Slot back;  // its song is looked up by resolve()
        back.used = true;
        back.role = library::roleFromKey(wanted->role).value_or(library::Role::Texture);
        back.gain = wanted->gain;
        back.mute = wanted->mute;
        back.wanted = *wanted;
        at(s) = std::move(back);
        if (!sceneWaiting()) mixer_.setGain(s, wanted->gain);
    }
    if (idle()) {  // what plays keeps its tempo and key
        masterWanted_ = state.master;
        masterTicket_ = 0;
    }
    projectSongs_ = state.songs;
    scenes_ = state.scenes;
    sharing_ = state.sharing;
    resolve();
    applyMutes();
}

void MixSession::undo()
{
    if (dragging_ || !canUndo() || !canRestore(undo_.undoTo())) return;
    const MixState to = undo_.undoTo();
    restore(to);
    undo_.undone(state());
}

void MixSession::redo()
{
    if (dragging_ || !canRedo() || !canRestore(undo_.redoTo())) return;
    const MixState to = undo_.redoTo();
    restore(to);
    undo_.redone(state());
}

void MixSession::songRemoved(std::int64_t ticket)
{
    for (auto& slot : slots_)
        if (slot.ticket == ticket) {
            slot.ticket = 0;
            slot.section = -1;
        }
    if (masterTicket_ == ticket) masterTicket_ = 0;
    if (keyTicket_ == ticket) setKeyTicket(0);
}

void MixSession::setKeyTicket(std::int64_t ticket)
{
    if (ticket == masterTicket_) ticket = 0;
    if (ticket == keyTicket_) return;
    keyTicket_ = ticket;
    ++keyVersion_;
}

void MixSession::setKeyShift(int semitones)
{
    semitones = std::clamp(semitones, -kMostKeyShift, kMostKeyShift);
    if (semitones == keyShift_) return;
    keyShift_ = semitones;
    ++keyVersion_;
}

std::optional<int> MixSession::mixKey() const
{
    const auto* from = song(keyTicket_);
    if (!from || !from->key) from = master();
    if (!from || !from->key) return std::nullopt;
    const int key = from->key->key;  // tonic * 2 + minor
    return ((key / 2 + keyShift_) % 12 + 12) % 12 * 2 + key % 2;
}

std::vector<std::string> MixSession::sectionLabels() const
{
    std::vector<std::string> labels;
    for (const auto& slot : slots_)
        if (const auto* s = song(slot.ticket))
            for (const auto& section : s->sections)
                if (std::find(labels.begin(), labels.end(), section.label) == labels.end()) labels.push_back(section.label);
    return labels;
}

void MixSession::allToSection(const std::string& label)
{
    for (auto& slot : slots_) {
        const auto* s = song(slot.ticket);
        if (!s) continue;
        const auto it = std::find_if(s->sections.begin(), s->sections.end(), [&](const auto& x) { return x.label == label; });
        if (it != s->sections.end()) slot.section = static_cast<int>(it - s->sections.begin());
    }
}

void MixSession::allToWholeSongs()
{
    for (auto& slot : slots_) slot.section = -1;
}

void MixSession::setClicks(bool on)
{
    clicks_ = on;
    mixer_.setClicks(on);
}

void MixSession::setMatched(bool on)
{
    matched_ = on;
    mixer_.setMatched(on);
}

void MixSession::setDjFilter(float position)
{
    djFilter_ = std::clamp(position, -1.0f, 1.0f);
    mixer_.setDjFilter(djFilter_);
}

void MixSession::setKills(std::uint32_t killed)
{
    kills_ = killed;
    mixer_.setKills(killed);
}

void MixSession::setPhraseBars(int bars)
{
    phraseBars_ = bars;
    mixer_.setPhraseBars(bars);
}

bool MixSession::sixColumns() const
{
    return guitarAndPiano_ || std::any_of(slots_.begin(), slots_.end(), [](const Slot& s) {
               return s.used && std::find(library::kSixStemTypes.begin(), library::kSixStemTypes.end(), s.wanted.stem) !=
                                    library::kSixStemTypes.end() && !s.wanted.song.hash.empty();
           });
}

bool MixSession::joins(const library::SongEntry& song, int stem) const
{
    return song.stems[static_cast<size_t>(stem)].type == "other" && library::hasSixStems(song.stems) && !sixColumns();
}

bool MixSession::slotChanging(int s) const
{
    return slot(s).used && slot(s).ticket != 0 &&
           (scene_.holding || loading() || slotLoading(s) || (mixer_.playing() && !std::isnan(mixer_.pendingSwapBeat(s))));
}

bool MixSession::idle() const
{
    if (mixer_.playing() || loading()) return false;
    return std::none_of(playing_.begin(), playing_.end(), [](const Playing& p) { return p.swap.valid(); });
}

void MixSession::normalize(Slot& slot) const
{
    const auto* s = song(slot.ticket);
    if (!s) return;
    slot.stem = std::clamp(slot.stem, 0, static_cast<int>(s->stems.size()) - 1);
    if (slot.section >= static_cast<int>(s->sections.size())) slot.section = -1;
}

void MixSession::update()
{
    resolve();
    if (!dragging_) undo_.observe(state());
    followChain();  // before the choices are sent: a scene it goes to holds them
    for (int s = 0; s < Mixer::kSlots; ++s) followChoices(s);
    finishLoading();
    followScene();
    followMoves();
    for (const auto& slot : slots_)
        if (slot.used) sections_.remember(slot.ticket, slot.stem, slot.section);
    const auto shared = sharedSlots();
    for (int s = 0; s < Mixer::kSlots; ++s) {
        mixer_.setThin(s, shared[static_cast<size_t>(s)].thin);
        mixer_.setTurn(s, shared[static_cast<size_t>(s)].turn);
        mixer_.setDrums(s, slot(s).used && slot(s).wanted.stem == "drums");
        const bool vocal = slot(s).used && slot(s).wanted.stem == "vocals";
        mixer_.setEchoOut(s, change_.how == Change::Cut && change_.echoVocals && vocal);
        mixer_.setBlend(s, vocal ? vocalBlend_ : 0.0);
    }
    mixer_.setDucking(ducking_);
}

void MixSession::setChangeStyle(ChangeStyle style)
{
    change_ = style;
    mixer_.setSwapBars(style.how == Change::Cut ? style.bars : 1);
}

bool MixSession::canMove() const
{
    return change_.how != Change::Cut && mixer_.playing() && !loading() && !sceneWaiting();
}

void MixSession::startLeaving(int s)
{
    leaving_[static_cast<size_t>(s)] = {true, false, false, 0.0};
    entering_[static_cast<size_t>(s)] = {};
}

int MixSession::bringIn(int from, int to, const library::PartRef& part)
{
    if (!canMove()) return -1;
    if (from >= 0) {  // next to it, in a slot of its own
        for (int s = 0; to < 0 && s < Mixer::kSlots; ++s)
            if (slot(s).used && slot(s).ticket == 0 && slot(s).wanted.song.hash.empty() && !leaving(s) && !slotLoading(s)) to = s;
        if (to < 0) {
            std::array<bool, Mixer::kSlots> before{};
            for (int s = 0; s < Mixer::kSlots; ++s) before[static_cast<size_t>(s)] = slot(s).used;
            addSlot(slot(from).role);
            for (int s = 0; s < Mixer::kSlots; ++s)
                if (slot(s).used && !before[static_cast<size_t>(s)]) to = s;
        }
        if (to < 0) return -1;
        setGain(to, slot(from).gain);
        setMute(to, slot(from).mute);
        if (solo_ == from) setSolo(to);
        startLeaving(from);
    }
    mixer_.setMove(to, {dsp::Move::Kind::In, change_.how == Change::Sweep, 1e12, 1e12 + 1.0});  // silent until it is known when
    entering_[static_cast<size_t>(to)] = {true, false, mixer_.masterBeat(), 0.0, from, change_};
    setPart(to, part);
    return to;
}

bool MixSession::takeOut(int s)
{
    if (!canMove() || leaving(s)) return false;
    startLeaving(s);
    const double bar = std::max(1, mixer_.beatClock().beatsPerBar);
    const double start = std::ceil((mixer_.masterBeat() + 0.05) / bar) * bar, end = start + change_.bars * bar;
    leaving_[static_cast<size_t>(s)] = {true, true, false, end};
    mixer_.setMove(s, {dsp::Move::Kind::Out, change_.how == Change::Sweep, start, end});
    return true;
}

void MixSession::followMoves()
{
    if (!mixer_.playing() && !loading()) cancelMoves();
    const double bar = std::max(1, mixer_.beatClock().beatsPerBar), now = mixer_.masterBeat();
    for (int s = 0; s < Mixer::kSlots; ++s) {
        auto& in = entering_[static_cast<size_t>(s)];
        if (in.on && !in.known && slot(s).ticket == 0) {  // turned off again before it came in
            if (in.from >= 0) leaving_[static_cast<size_t>(in.from)] = {true, true, false, now};
            if (in.from >= 0) mixer_.setMove(in.from, {dsp::Move::Kind::Out, false, now, now + bar});
            in = {};
            mixer_.setMove(s, {});
        }
        if (in.on && !in.known && !slotLoading(s)) {
            const double lands = mixer_.pendingSwapBeat(s);
            const bool late = now > in.asked + 2.0 * bar;  // it must have landed between two frames
            if (!std::isnan(lands) || late) {
                in.known = true;
                in.start = std::isnan(lands) ? std::floor(now / bar) * bar : lands;
                const double end = in.start + in.style.bars * bar;
                const bool sweep = in.style.how == Change::Sweep;
                mixer_.setMove(s, {dsp::Move::Kind::In, sweep, in.start, end});
                if (in.from >= 0 && leaving(in.from)) {
                    leaving_[static_cast<size_t>(in.from)] = {true, true, false, end};
                    mixer_.setMove(in.from, {dsp::Move::Kind::Out, sweep, in.start, end});
                }
            }
        }
        if (in.on && in.known && now > in.start + in.style.bars * bar + 0.5) {
            in = {};
            mixer_.setMove(s, {});
        }
        auto& out = leaving_[static_cast<size_t>(s)];
        if (!out.on || !out.known || now < out.end + 0.5) continue;
        if (!out.cleared) {  // silent: its part can go
            out.cleared = true;
            clearSlot(s);
        } else if (now > out.end + 3.0 * bar && slot(s).ticket == 0 && !slotLoading(s) && std::isnan(mixer_.pendingSwapBeat(s))) {
            out = {};
            mixer_.setMove(s, {});
        }
    }
}

// What was on its way in is there, what was on its way out is gone.
void MixSession::cancelMoves()
{
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const bool out = leaving(s);
        if (!out && !entering_[static_cast<size_t>(s)].on) continue;
        leaving_[static_cast<size_t>(s)] = {};
        entering_[static_cast<size_t>(s)] = {};
        if (out) {
            if (mixer_.playing()) mixer_.remove(s);
            clearSlot(s);
            auto& playing = playing_[static_cast<size_t>(s)];
            playing.ticket = 0;
            playing.stem = playing.section = -1;
            playing.joined = false;
        }
        mixer_.setMove(s, {});
    }
}

project::Sharing MixSession::sharing(std::string_view stem) const
{
    for (const auto& x : sharing_)
        if (x.stem == stem) return x;
    return {std::string(stem)};
}

void MixSession::setSharing(const project::Sharing& sharing)
{
    std::erase_if(sharing_, [&](const auto& x) { return x.stem == sharing.stem; });
    if (sharing.split || sharing.turnBars > 0) sharing_.push_back(sharing);
}

// The parts of each kind that are heard, in the order of the rows: the first one keeps its lows.
std::array<MixSession::Shared, Mixer::kSlots> MixSession::sharedSlots() const
{
    std::array<Shared, Mixer::kSlots> all{};
    for (const auto& share : sharing_) {
        std::vector<int> parts;
        for (const auto& row : projectSongs_)
            for (int s = 0; s < Mixer::kSlots; ++s)
                if (slot(s).used && !leaving(s) && song(slot(s).ticket) && !slot(s).mute && (solo_ < 0 || solo_ == s) && slot(s).wanted.song.hash == row.hash &&
                    slot(s).wanted.stem == share.stem)
                    parts.push_back(s);
        const int count = static_cast<int>(parts.size());
        for (int i = 0; count > 1 && i < count; ++i)
            all[static_cast<size_t>(parts[static_cast<size_t>(i)])] = {share.split && i > 0, {share.turnBars, i, count}};
    }
    return all;
}

project::Scene MixSession::sceneOf() const
{
    project::Scene scene;
    const MixState now = state();
    for (const auto& slot : now.slots)
        if (slot && !slot->song.hash.empty()) scene.slots.push_back(*slot);
    return scene;
}

bool MixSession::saveScene(int n)
{
    auto scene = sceneOf();
    if (scene.slots.empty()) return false;
    scenes_[static_cast<size_t>(n)] = std::move(scene);
    return true;
}

void MixSession::clearScene(int n)
{
    scenes_[static_cast<size_t>(n)] = {};
}

int MixSession::sceneNow() const
{
    // By what plays, not by which slots play it.
    const auto same = [](const std::vector<project::Slot>& a, const std::vector<project::Slot>& b) {
        const auto like = [](project::Slot x) {
            x.role.clear();
            x.song.title.clear();
            return x;
        };
        return a.size() == b.size() && std::all_of(a.begin(), a.end(), [&](const auto& x) {
                   return std::any_of(b.begin(), b.end(), [&](const auto& y) { return like(x) == like(y); });
               });
    };
    const auto now = sceneOf();
    for (int n = 0; n < project::kScenes; ++n)
        if (hasScene(n) && same(now.slots, scenes_[static_cast<size_t>(n)].slots)) return n;
    return -1;
}

bool MixSession::goToScene(int n, double notBefore)
{
    if (!hasScene(n) || loading()) return false;
    const auto parts = scenes_[static_cast<size_t>(n)].slots;
    cancelMoves();
    const bool live = mixer_.playing();
    if (live) holdForBar(n, notBefore);
    solo_ = -1;

    // What already plays stays in its slot; the rest takes the places that become free.
    std::array<const project::Slot*, Mixer::kSlots> wanted{};
    std::vector<const project::Slot*> rest;
    for (const auto& part : parts) {
        int found = -1;
        for (int s = 0; found < 0 && s < Mixer::kSlots; ++s)
            if (slot(s).used && !wanted[static_cast<size_t>(s)] && slot(s).wanted.song.hash == part.song.hash && slot(s).wanted.stem == part.stem)
                found = s;
        if (found >= 0) wanted[static_cast<size_t>(found)] = &part;
        else rest.push_back(&part);
    }
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (slot(s).used && !wanted[static_cast<size_t>(s)]) clearSlot(s);
    for (const auto* part : rest) {
        const auto role = library::roleFromKey(part->role).value_or(library::Role::Texture);
        const auto open = [&](int s) { return slot(s).used && !wanted[static_cast<size_t>(s)]; };
        int found = -1;
        for (int s = 0; found < 0 && s < Mixer::kSlots; ++s)
            if (open(s) && slot(s).role == role) found = s;
        if (found < 0) addSlot(role);
        for (int s = 0; found < 0 && s < Mixer::kSlots; ++s)
            if (open(s)) found = s;
        if (found >= 0) wanted[static_cast<size_t>(found)] = part;
    }
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto* part = wanted[static_cast<size_t>(s)];
        if (!part) continue;
        Slot next;  // its song is looked up by resolve()
        next.used = true;
        next.role = slot(s).role;
        next.gain = part->gain;
        next.mute = part->mute;
        next.wanted = *part;
        at(s) = std::move(next);
    }
    resolve();
    if (!live) sendLevels();
    return true;
}

// Held from now: the section changes, swaps and removals all land on one bar line, none on a
// phrase line of its own.
void MixSession::holdForBar(int scene, double notBefore)
{
    scene_ = {true, false, 0.0, notBefore, scene};
    mixer_.holdChanges(true);
}

bool MixSession::changeTogether()
{
    if (loading()) return false;
    cancelMoves();
    if (mixer_.playing()) holdForBar(-1, 0.0);
    setSolo(-1);
    return true;
}

double MixSession::sceneLandingBeat(int chosen) const
{
    const auto* lead = master();
    if (!afterVocal_ || !mixer_.playing() || !lead || !lead->beats) return 0.0;
    const double now = mixer_.masterBeat();
    std::vector<dsp::BeatWarp> warps;
    warps.reserve(Mixer::kSlots);  // the vocals point into it
    std::vector<PlayingVocal> vocals;
    int pick = -1;
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto& slot = this->slot(s);
        const auto& part = playing_[static_cast<size_t>(s)];
        const auto* song = this->song(part.ticket);
        if (!slot.used || slot.mute || (solo_ >= 0 && s != solo_) || !(slot.gain > 0.0f) || !song || !song->beats) continue;
        if (part.stem < 0 || part.stem >= static_cast<int>(song->stems.size())) continue;
        const auto& stem = song->stems[static_cast<size_t>(part.stem)];
        const double progress = mixer_.sectionProgress(s, now), length = mixer_.loopLength(s);
        if (stem.type != "vocals" || !stem.features || progress < 0.0 || !(length > 0.0)) continue;
        const double perMaster = lockPlan(*lead, *song).perMaster;
        const auto loop = slotLoop(*song, part.section, perMaster);
        const double start = loop ? loop->start : 0.0;  // the whole song: from its first Beat 1
        warps.push_back(partWarp(*song->beats, perMaster));
        if (s == chosen) pick = static_cast<int>(vocals.size());
        vocals.push_back({&*stem.features, &warps.back(), start, start + length, start + progress * length, slot.gain * stem.gain});
    }
    if (vocals.empty()) return 0.0;
    return session::sceneLandingBeat(vocals, pick, now, mixer_.beatClock().beatsPerBar);
}

std::array<bool, project::kScenes> MixSession::keptScenes() const
{
    std::array<bool, project::kScenes> kept{};
    for (int n = 0; n < project::kScenes; ++n) kept[static_cast<size_t>(n)] = hasScene(n);
    return kept;
}

std::optional<SceneChain::Step> MixSession::sceneComing() const
{
    if (scene_.scene >= 0 && scene_.landing) return SceneChain::Step{scene_.scene, scene_.beat};
    if (scene_.scene >= 0 && scene_.holding) return SceneChain::Step{scene_.scene, scene_.notBefore > 0.0 ? scene_.notBefore : std::nan("")};
    return chain_.next(keptScenes());
}

bool MixSession::startChain()
{
    const bool live = mixer_.playing();
    double from = 0.0;  // stopped: the first scene is there when play starts
    if (live) {  // a bar from now, so its parts can load
        const double bar = std::max(1, mixer_.beatClock().beatsPerBar);
        from = (std::ceil(mixer_.masterBeat() / bar) + 1.0) * bar;
    }
    const auto first = chain_.start(keptScenes(), from, mixer_.beatClock().beatsPerBar);
    if (!first) return false;
    goToScene(first->scene, first->beat);
    wasPlaying_ = live;
    return true;
}

// The chain asks for the next scene two bars early; the scene holds until its bar line.
void MixSession::followChain()
{
    const bool live = mixer_.playing();
    if (wasPlaying_ && !live) chain_.stop();
    wasPlaying_ = live;
    if (!live || !chain_.on()) return;
    const double lead = 2.0 * std::max(1, mixer_.beatClock().beatsPerBar);
    if (const auto step = chain_.due(keptScenes(), mixer_.masterBeat(), lead)) goToScene(step->scene, step->beat);
}

// A slot that was still loading what it was told before starts on its new part a frame later.
bool MixSession::loaded(int s) const
{
    const auto& playing = playing_[static_cast<size_t>(s)];
    if (playing.swap.valid()) return false;
    if (!slot(s).used || !master()) return true;
    const auto* chosen = song(slot(s).ticket);
    return playing.ticket == (chosen ? chosen->ticket : 0) && playing.stem == (chosen ? slot(s).stem : -1);
}

// A scene waits until all its parts are loaded, then everything is let go at once for one bar line.
void MixSession::followScene()
{
    if (sceneWaiting() && !mixer_.playing()) {
        scene_ = {};
        sendLevels();
    }
    bool all = scene_.holding;
    for (int s = 0; all && s < Mixer::kSlots; ++s) all = loaded(s);
    if (all) {
        const BeatClock clock = mixer_.beatClock();
        const double bar = std::max(1, clock.beatsPerBar);
        const double ahead = clock.beatsPerFrame * clock.sampleRate * 0.13;  // what the mixer has rendered already
        const double line = std::ceil((mixer_.masterBeat() + ahead) / bar) * bar;
        if (line + 0.5 >= scene_.notBefore) scene_ = {false, true, line, 0.0, scene_.scene};  // else: loaded early, still waits
    }
    // Released with the scene's bar line: the worker may not have reached the bar line before it yet,
    // and what waited must not land there.
    mixer_.holdChanges(hold_ || scene_.holding, scene_.landing ? scene_.beat : 0.0);
    if (!scene_.landing) return;
    for (int s = 0; s < Mixer::kSlots; ++s)
        for (const double beat : {mixer_.pendingSwapBeat(s), mixer_.pendingSectionBeat(s)})
            if (!std::isnan(beat)) scene_.beat = std::max(scene_.beat, beat);
    if (hold_ || mixer_.masterBeat() < scene_.beat) return;
    scene_ = {};
    sendLevels();
}

void MixSession::resolve()
{
    if (masterTicket_ == 0)
        if (const auto* found = songByHash(masterWanted_.hash)) masterTicket_ = found->ticket;
    if (const auto* found = master()) masterWanted_ = {found->hash, found->title};
    for (auto& slot : slots_) {
        if (!slot.used) continue;
        if (!song(slot.ticket)) slot.ticket = 0;
        if (slot.ticket == 0) {
            if (const auto* found = songByHash(slot.wanted.song.hash)) {
                const auto stem = std::find_if(found->stems.begin(), found->stems.end(),
                                               [&](const auto& x) { return x.type == slot.wanted.stem; });
                if (stem == found->stems.end()) continue;  // guitar or piano of a song no longer split in 6
                slot.ticket = found->ticket;
                slot.stem = static_cast<int>(stem - found->stems.begin());
                slot.section = findSection(*found, slot.wanted.section);
            }
        }
        if (const auto* found = song(slot.ticket)) {
            normalize(slot);
            slot.wanted.song = {found->hash, found->title};
            slot.wanted.stem = found->stems[static_cast<size_t>(slot.stem)].type;
            slot.wanted.section.reset();
            if (slot.section >= 0) {
                const auto& section = found->sections[static_cast<size_t>(slot.section)];
                slot.wanted.section = project::SectionRef{section.label, section.start};
            }
        }
        keepInProject(slot.wanted.song);
    }
    keepInProject(masterWanted_);
}

void MixSession::followChoices(int s)
{
    const auto& slot = this->slot(s);
    auto& playing = playing_[static_cast<size_t>(s)];
    if (!slot.used) {  // a swap still decoding for a removed slot: dropped when ready
        if (ready(playing.swap)) {
            try {
                playing.swap.get();
            } catch (const std::exception&) {
            }
        }
        return;
    }
    const auto* lead = master();
    const auto* chosen = song(slot.ticket);
    const std::int64_t wantTicket = chosen ? chosen->ticket : 0;
    const int wantStem = chosen ? slot.stem : -1;
    const int wantSection = chosen ? slot.section : -1;
    const bool wantJoined = chosen && joins(*chosen, slot.stem);
    if (mixer_.playing() && lead && !playing.swap.valid()) {
        if (wantTicket != playing.ticket || wantStem != playing.stem || wantJoined != playing.joined ||
            (chosen && playing.keyVersion != keyVersion_)) {
            // Load the new choice, then hand it to the mixer for the next bar.
            playing.ticket = wantTicket;
            playing.stem = wantStem;
            playing.section = wantSection;
            playing.joined = wantJoined;
            playing.keyVersion = keyVersion_;
            std::optional<SlotRequest> wanted;
            if (chosen) wanted = request(*lead, *chosen, slot);
            playing.swap = std::async(std::launch::async, [wanted]() -> std::optional<PartSource> {
                if (!wanted) return std::nullopt;
                return loadPart(*wanted);
            });
        } else if (chosen && wantSection != playing.section) {
            // Same part, another section: moves there at the next phrase line.
            if (mixer_.setSection(s, slotLoop(*chosen, slot.section, lockPlan(*lead, *chosen).perMaster)))
                playing.section = wantSection;
        }
    }
    if (ready(playing.swap)) {
        try {
            mixer_.swap(s, playing.swap.get());
        } catch (const std::exception& e) {
            error_ = e.what();
        }
    }
}

SlotRequest MixSession::request(const library::SongEntry& master, const library::SongEntry& song, const Slot& slot) const
{
    const auto& stem = song.stems[static_cast<size_t>(slot.stem)];
    const LockPlan plan = lockPlan(master, song, this->song(keyTicket_), keyShift_);
    SlotRequest r{utf8(library_.stemPath(stem)), stem.gain, {}, stemMatchGain(stem), *song.beats, plan.perMaster, plan.transpose,
                  slotLoop(song, slot.section, plan.perMaster)};
    if (joins(song, slot.stem)) {
        double power = 0.0;  // of the three stems: close to the loudness of their sum
        bool measured = true;
        for (const auto& x : song.stems) {
            const bool extra = std::find(library::kSixStemTypes.begin(), library::kSixStemTypes.end(), x.type) != library::kSixStemTypes.end();
            if (!extra && x.type != "other") continue;
            if (extra) r.added.emplace_back(utf8(library_.stemPath(x)), x.gain);
            if (x.loudness) power += std::pow(10.0, *x.loudness / 10.0);
            else measured = false;
        }
        library::StemRecord sum;
        if (measured && power > 0.0) sum.loudness = std::max(10.0 * std::log10(power), library::kSilentLoudness);
        r.matchGain = stemMatchGain(sum);
    }
    return r;
}

SlotRequests MixSession::requests(const library::SongEntry& master) const
{
    SlotRequests all;
    for (size_t s = 0; s < slots_.size(); ++s)
        if (const auto* chosen = slots_[s].used ? song(slots_[s].ticket) : nullptr)
            all[s] = request(master, *chosen, slots_[s]);
    return all;
}

void MixSession::play()
{
    const auto* lead = master();
    if (loading() || !lead || !anySlotFilled()) return;
    error_.clear();
    SlotRequests wanted = requests(*lead);
    for (size_t s = 0; s < slots_.size(); ++s) {  // what this start plays, so later changes become swaps
        const bool filled = wanted[s].has_value();
        playing_[s].ticket = filled ? slots_[s].ticket : 0;
        playing_[s].stem = filled ? slots_[s].stem : -1;
        playing_[s].section = filled ? slots_[s].section : -1;
        const auto* chosen = filled ? song(slots_[s].ticket) : nullptr;
        playing_[s].joined = chosen && joins(*chosen, slots_[s].stem);
        playing_[s].keyVersion = keyVersion_;
    }
    mixer_.setPhraseBars(phraseBars_);
    loading_ = std::async(std::launch::async, [wanted = std::move(wanted), bpm = analysis::medianBpm(lead->beats->beats)] {
        return loadSetup(wanted, bpm);
    });
}

void MixSession::finishLoading()
{
    if (!ready(loading_)) return;
    try {
        player_.pause();  // one thing at a time
        Mixer::Setup setup = loading_.get();
        for (size_t s = 0; s < slots_.size(); ++s)
            if (!slots_[s].used) setup.slots[s].reset();  // removed while loading
        mixer_.start(std::move(setup));
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

std::optional<MixSession::SlotFit> MixSession::fit(int s) const
{
    const auto* lead = master();
    if (!lead) return std::nullopt;
    std::optional<analysis::FitPart> part;
    std::vector<analysis::FitPart> others;
    for (int i = 0; i < Mixer::kSlots; ++i) {
        const auto* chosen = song(slot(i).ticket);
        if (!chosen) continue;
        auto p = library::fitPart(*chosen, slot(i).stem, slot(i).section);
        if (i == s) part = std::move(p);
        else if (!slot(i).mute) others.push_back(std::move(p));
    }
    if (!part) return std::nullopt;
    return SlotFit{analysis::fitScore(*part, library::fitMaster(*lead), others), part->pitched};
}

const std::vector<library::Suggestion>& MixSession::suggestions(int s)
{
    const auto* lead = master();
    if (!lead) {
        suggestions_.clear();
        suggestionsFor_.clear();
        return suggestions_;
    }
    // The other unmuted, filled slots are the mix; their stems are not suggested again.
    std::vector<library::PartRef> mix, playing;
    const library::Role role = slot(s).role;
    std::string key = std::to_string(s) + "|" + std::string(library::roleKey(role)) + "|" + std::to_string(lead->ticket) + "|" +
                      std::to_string(library_.songs().size());
    for (int i = 0; i < Mixer::kSlots; ++i) {
        const auto& other = slot(i);
        key += "|" + std::to_string(other.ticket) + "," + std::to_string(other.stem) + "," + std::to_string(other.section) +
               "," + (other.mute ? "m" : "");
        if (i == s || other.ticket == 0) continue;
        playing.push_back({other.ticket, other.stem, other.section});
        if (!other.mute) mix.push_back(playing.back());
    }
    if (key != suggestionsFor_) {  // worked out again only when the mix changes
        suggestions_ = library::suggest(library_.songs(), *lead, mix, playing, 5, role);
        suggestionsFor_ = key;
    }
    return suggestions_;
}

const std::vector<library::Suggestion>& MixSession::columnFits(int s)
{
    const auto* lead = master();
    const auto* now = slot(s).used ? song(slot(s).ticket) : nullptr;
    if (!lead || !now) {
        columnFits_.clear();
        columnFitsFor_.clear();
        return columnFits_;
    }
    const std::string& type = now->stems[static_cast<size_t>(slot(s).stem)].type;
    std::string key = std::to_string(s) + "|" + type + "|" + std::to_string(lead->ticket) + "|" + std::to_string(songs().size());
    std::vector<library::PartRef> mix, playing{{now->ticket, slot(s).stem, -1}};
    for (int i = 0; i < Mixer::kSlots; ++i) {
        const auto& other = slot(i);
        if (i == s) {  // its section does not matter
            key += "|" + std::to_string(other.ticket);
            continue;
        }
        key += "|" + std::to_string(other.ticket) + "," + std::to_string(other.stem) + "," + std::to_string(other.section) + "," +
               (other.mute ? "m" : "");
        if (!other.used || other.ticket == 0) continue;
        playing.push_back({other.ticket, other.stem, other.section});
        if (!other.mute) mix.push_back(playing.back());
    }
    if (key == columnFitsFor_) return columnFits_;  // worked out again only when the mix changes
    columnFitsFor_ = key;
    columnFits_ = library::suggest(library_.songs(), *lead, mix, playing, std::numeric_limits<int>::max());
    std::erase_if(columnFits_, [&](const library::Suggestion& f) {
        const auto* other = song(f.part.ticket);
        return !other || other->stems[static_cast<size_t>(f.part.stem)].type != type;
    });
    return columnFits_;
}

ExportJob MixSession::exportJob(int bars) const
{
    ExportJob job;
    std::vector<std::string> titles;
    const auto shared = sharedSlots();
    for (size_t s = 0; s < slots_.size(); ++s) {
        const auto& slot = slots_[s];
        job.gains[s] = slot.gain;
        job.mutes[s] = slot.mute;
        job.drums[s] = slot.used && slot.wanted.stem == "drums";
        job.thin[s] = shared[s].thin;
        job.turns[s] = shared[s].turn;
        const auto* chosen = slot.used && !leaving(static_cast<int>(s)) ? song(slot.ticket) : nullptr;
        if (!chosen) job.mutes[s] = true;
        if (chosen && !slot.mute && slot.gain > 0.0f) titles.push_back(chosen->title);
    }
    if (const auto* lead = master())
        job.load = [wanted = requests(*lead), bpm = analysis::medianBpm(lead->beats->beats)] { return loadSetup(wanted, bpm); };
    job.ducking = ducking_;
    job.matched = matched_;
    job.bars = bars;
    job.name = exportName(titles, bars);
    return job;
}

project::Project MixSession::capture() const
{
    project::Project p;
    p.master = masterWanted_;
    p.songs = projectSongs_;
    p.scenes = scenes_;
    p.sharing = sharing_;
    p.clicks = clicks_;
    p.matched = matched_;
    p.phraseBars = phraseBars_;
    p.ducking = ducking_;
    for (size_t s = 0; s < slots_.size(); ++s) {
        const auto& slot = slots_[s];
        if (!slot.used) continue;
        project::Slot saved = leaving(static_cast<int>(s)) ? project::Slot{} : slot.wanted;
        saved.role = library::roleKey(slot.role);
        saved.gain = slot.gain;
        saved.mute = slot.mute;
        p.slots.push_back(std::move(saved));
    }
    return p;
}

void MixSession::apply(const project::Project& p)
{
    cancelMoves();
    for (int s = 0; s < Mixer::kSlots; ++s) removeSlot(s);
    solo_ = -1;
    masterTicket_ = 0;
    keyTicket_ = 0;  // another project: its own key
    keyShift_ = 0;
    ++keyVersion_;
    sections_.clear();
    chain_.stop();
    masterWanted_ = p.master;
    projectSongs_ = p.songs;
    guests_.clear();
    scenes_ = p.scenes;
    sharing_ = p.sharing;
    scene_ = {};
    error_.clear();
    setClicks(p.clicks);
    setMatched(p.matched);
    setPhraseBars(p.phraseBars);
    ducking_ = p.ducking;
    setKills(0);
    setDjFilter(0.0f);
    for (int s = 0; s < Mixer::kSlots && s < static_cast<int>(p.slots.size()); ++s) {
        const auto& saved = p.slots[static_cast<size_t>(s)];
        addSlot(library::roleFromKey(saved.role).value_or(library::Role::Texture));  // the first free one: s
        at(s).wanted = saved;
        setGain(s, saved.gain);
        setMute(s, saved.mute);
    }
    resolve();
    undo_.restart(state());
}

}  // namespace sinter::session
