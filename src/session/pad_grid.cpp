#include "session/pad_grid.h"

#include "library/suggestions.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace sinter::session {

namespace {

constexpr std::array<const char*, 6> kColumns{"vocals", "drums", "bass", "other", "guitar", "piano"};

int stemIndex(const library::SongEntry& song, std::string_view stem)
{
    const auto it = std::find_if(song.stems.begin(), song.stems.end(), [&](const auto& s) { return s.type == stem; });
    return it == song.stems.end() ? -1 : static_cast<int>(it - song.stems.begin());
}

// A slot for a new part: an empty one of its role, a new one, or any empty one. A slot waiting
// for a missing song is not empty.
int freeSlot(MixSession& mix, library::Role role)
{
    const auto empty = [&](int s) { return mix.slot(s).used && !mix.leaving(s) && mix.slot(s).ticket == 0 && mix.slot(s).wanted.song.hash.empty(); };
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (empty(s) && mix.slot(s).role == role) return s;
    if (mix.usedSlots() < Mixer::kSlots) {
        std::array<bool, Mixer::kSlots> before{};
        for (int s = 0; s < Mixer::kSlots; ++s) before[static_cast<size_t>(s)] = mix.slot(s).used;
        mix.addSlot(role);
        for (int s = 0; s < Mixer::kSlots; ++s)
            if (mix.slot(s).used && !before[static_cast<size_t>(s)]) return s;
    }
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (empty(s)) return s;
    return -1;
}

}  // namespace

std::span<const char* const> padColumns(const MixSession& mix)
{
    return std::span<const char* const>(kColumns).first(mix.sixColumns() ? 6 : 4);
}

std::vector<const library::SongEntry*> padSongs(const MixSession& mix)
{
    std::vector<const library::SongEntry*> rows;
    for (const auto& song : mix.projectSongs())
        if (const auto* found = mix.songByHash(song.hash)) rows.push_back(found);
    return rows;
}

int padSlot(const MixSession& mix, const library::SongEntry& song, std::string_view stem)
{
    const int index = stemIndex(song, stem);
    for (int s = 0; index >= 0 && s < Mixer::kSlots; ++s)
        if (mix.slot(s).used && !mix.leaving(s) && mix.slot(s).ticket == song.ticket && mix.slot(s).stem == index) return s;
    return -1;
}

int columnSlot(const MixSession& mix, std::string_view stem)
{
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto* song = mix.slot(s).used && !mix.leaving(s) ? mix.song(mix.slot(s).ticket) : nullptr;
        if (song && stemIndex(*song, stem) == mix.slot(s).stem) return s;
    }
    return -1;
}

PadState padState(const MixSession& mix, const library::SongEntry& song, std::string_view stem)
{
    const int index = stemIndex(song, stem);
    if (index < 0) return PadState::None;
    for (int s = 0; s < Mixer::kSlots; ++s)
        if (mix.leaving(s) && mix.slot(s).ticket == song.ticket && mix.slot(s).stem == index) return PadState::Waiting;
    const int s = padSlot(mix, song, stem);
    if (s < 0) return PadState::Off;
    return mix.slotChanging(s) ? PadState::Waiting : PadState::On;
}

int pressPad(MixSession& mix, const library::SongEntry& song, std::string_view stem, bool add)
{
    const int index = stemIndex(song, stem);
    if (index < 0) return -1;
    if (const int on = padSlot(mix, song, stem); on >= 0) {
        if (!mix.takeOut(on)) mix.clearSlot(on);
        return -1;
    }
    int s = add ? -1 : columnSlot(mix, stem);
    // The section this pad played last, if the song still has it.
    const int last = mix.lastSection(song.ticket, index);
    const library::PartRef part{song.ticket, index, last < std::ssize(song.sections) ? last : -1};
    if (s >= 0)
        if (const int now = mix.bringIn(s, -1, part); now >= 0) return now;
    const bool fresh = s < 0;
    if (fresh) {
        s = freeSlot(mix, library::stemRole(song, index));
        if (s < 0) return -1;
        if (mix.slot(s).mute) mix.setMute(s, false);  // turned off muted: pressed to be heard
        mix.setGain(s, 1.0f);  // not the volume of the part it played before
    }
    if (!mix.master()) mix.setMaster(song.ticket);
    if (fresh && mix.bringIn(-1, s, part) >= 0) return s;
    mix.setPart(s, part);
    return s;
}

}  // namespace sinter::session
