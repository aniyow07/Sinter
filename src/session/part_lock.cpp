#include "session/part_lock.h"

#include "analysis/beat_tracker.h"
#include "audio/audio_file.h"
#include "dsp/beat_warp.h"
#include "dsp/key_shift.h"
#include "dsp/loudness.h"

#include <stdexcept>
#include <utility>

namespace sinter::session {

namespace {

// The warp a part follows: its cleaned beats, master beat 0 on its first Beat 1.
dsp::BeatWarp lockedWarp(const library::BeatRecord& beats, double perMaster)
{
    const auto cleaned = dsp::cleanBeats(beats.beats, beats.downbeats.empty() ? 0 : beats.downbeats.front());
    return dsp::BeatWarp(cleaned.beats, cleaned.firstDownbeat, perMaster);
}

}  // namespace

LockPlan lockPlan(const library::SongEntry& master, const library::SongEntry& part, const library::SongEntry* keyFrom, int shift)
{
    const library::SongEntry& keySong = keyFrom != nullptr && keyFrom->key ? *keyFrom : master;
    LockPlan p;
    p.masterBpm = analysis::medianBpm(master.beats->beats);
    p.partBpm = analysis::medianBpm(part.beats->beats);
    p.perMaster = dsp::halfOrDoubleTime(p.partBpm, p.masterBpm);
    p.stretch = dsp::stretchRatio(p.partBpm, p.masterBpm, p.perMaster);
    if (keySong.key && part.key) {
        p.keyShift = dsp::keyShiftSemitones(part.key->key, keySong.key->key);
        p.transpose = dsp::transposeSemitones(part.key->key, part.key->tuningCents, keySong.key->key, keySong.key->tuningCents);
    }
    p.keyShift += shift;
    p.transpose += shift;
    return p;
}

std::optional<PartSource::SectionLoop> slotLoop(const library::SongEntry& song, int section, double perMaster)
{
    if (section < 0 || section >= static_cast<int>(song.sections.size()) || !song.beats) return std::nullopt;
    const auto& s = song.sections[static_cast<size_t>(section)];
    return sectionLoop(lockedWarp(*song.beats, perMaster), s.start, s.end, 4);
}

float stemMatchGain(const library::StemRecord& stem)
{
    return stem.loudness ? dsp::matchGain(*stem.loudness) : 1.0f;  // unmeasured: as it is
}

PartSource loadPart(const SlotRequest& request)
{
    DecodeResult decoded = decodeAudioFile(request.path);
    if (!decoded.audio) throw std::runtime_error(decoded.error);
    PartSource part;
    part.channels = std::move(decoded.audio->channels);
    part.sampleRate = decoded.audio->sampleRate;
    part.gain = request.gain;
    for (const auto& [path, gain] : request.added) {  // the stems of one song: same rate and length
        const DecodeResult more = decodeAudioFile(path);
        if (!more.audio) throw std::runtime_error(more.error);
        for (size_t c = 0; c < part.channels.size() && c < more.audio->channels.size(); ++c) {
            auto& to = part.channels[c];
            const auto& from = more.audio->channels[c];
            for (size_t i = 0; i < to.size() && i < from.size(); ++i) to[i] += from[i] * (gain / part.gain);
        }
    }
    part.matchGain = request.matchGain;
    part.warp = lockedWarp(request.beats, request.perMaster);
    part.transposeSemitones = request.transpose;
    part.loop = request.loop;
    return part;
}

Mixer::Setup loadSetup(const SlotRequests& requests, double masterBpm)
{
    Mixer::Setup setup;
    setup.masterBpm = masterBpm;
    for (size_t s = 0; s < requests.size(); ++s)
        if (requests[s]) setup.slots[s] = loadPart(*requests[s]);
    return setup;
}

}  // namespace sinter::session
