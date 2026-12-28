#include "library/library.h"

#include "analysis/beat_model.h"
#include "analysis/features.h"
#include "analysis/key_model.h"
#include "analysis/section_model.h"
#include "audio/audio_file.h"
#include "dsp/loudness.h"
#include "library/model_files.h"
#include "library/overrides.h"
#include "library/roles.h"
#include "library/stem_cache.h"
#include "separation/stem_splitter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <thread>

namespace sinter::library {

namespace {

// The detected sections on the bar grid of the (fixed) beats.
std::vector<SongSection> sectionsOnBars(const SectionsRecord& detected, const BeatRecord& beats, double duration)
{
    std::vector<double> barStarts;
    for (const auto i : beats.downbeats) barStarts.push_back(beats.beats[static_cast<size_t>(i)]);
    std::vector<analysis::Section> sections;
    for (const auto& r : detected.sections) sections.push_back({r.start, r.end, r.label});
    std::vector<SongSection> out;
    for (const auto& b : analysis::snapToBars(sections, barStarts)) {
        const SectionRecord& r = detected.sections[static_cast<size_t>(b.index)];
        SongSection s;
        s.startBar = b.startBar;
        s.endBar = b.endBar;
        s.start = b.startBar == 0 ? 0.0 : barStarts[static_cast<size_t>(b.startBar)];
        s.end = b.endBar < static_cast<int>(barStarts.size()) ? barStarts[static_cast<size_t>(b.endBar)] : duration;
        s.label = b.label;
        s.key = r.key;
        s.keyConfidence = r.keyConfidence;
        out.push_back(std::move(s));
    }
    return out;
}

// The entry's beats, key, sections and stem roles with its manual fixes applied.
void applyFixes(SongEntry& e)
{
    e.roles = applyRoleFixes(e.stems, e.overrides);
    e.beats = e.detectedBeats ? std::optional<BeatRecord>(applyBeatFixes(*e.detectedBeats, e.overrides)) : std::nullopt;
    e.key = e.detectedKey ? std::optional<KeyRecord>(applyKeyFix(*e.detectedKey, e.overrides)) : std::nullopt;
    e.sections = e.detectedSections && e.beats
                     ? sectionsOnBars(applySectionFixes(*e.detectedSections, e.overrides, e.durationSeconds), *e.beats,
                                      e.durationSeconds)
                     : std::vector<SongSection>{};
}

std::filesystem::path fromUtf8(const std::string& s)
{
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

BeatRecord toRecord(const analysis::Beats& found)
{
    BeatRecord r;
    r.beats = found.beats;
    for (const double t : found.downbeats) {
        // Each Beat 1 is one of the beats: store its index.
        auto it = std::lower_bound(r.beats.begin(), r.beats.end(), t);
        if (it != r.beats.begin() && (it == r.beats.end() || std::abs(*(it - 1) - t) < std::abs(*it - t))) --it;
        if (it == r.beats.end()) continue;
        const auto index = static_cast<std::int32_t>(it - r.beats.begin());
        if (r.downbeats.empty() || r.downbeats.back() != index) r.downbeats.push_back(index);
    }
    return r;
}

}  // namespace

Library::BeatFunction Library::beatTracker(std::filesystem::path modelsDir)
{
    // Opened on first use, on the import worker, and kept for the next songs.
    auto model = std::make_shared<std::unique_ptr<analysis::BeatModel>>();
    return [modelsDir = std::move(modelsDir), model](const separation::Planar& channels, double sampleRate) {
        if (!*model) *model = std::make_unique<analysis::BeatModel>(modelsDir);
        return toRecord((*model)->track(channels, sampleRate));
    };
}

Library::KeyFunction Library::keyDetector(std::filesystem::path modelsDir)
{
    auto model = std::make_shared<std::unique_ptr<analysis::KeyModel>>();
    return [modelsDir = std::move(modelsDir), model](const separation::Planar& channels, double sampleRate) {
        if (!*model) *model = std::make_unique<analysis::KeyModel>(modelsDir);
        const analysis::KeyResult found = (*model)->detect(channels, sampleRate);
        KeyRecord r;
        r.probabilities = found.probabilities;
        r.key = found.key;
        r.confidence = found.confidence;
        r.tuningCents = found.tuningCents;
        return r;
    };
}

Library::SectionFunction Library::sectionFinder(std::filesystem::path modelsDir)
{
    return [modelsDir = std::move(modelsDir)](const separation::Planar& channels, double sampleRate) {
        analysis::SectionModel model(modelsDir);  // let go after the song: its GPU memory goes back
        std::vector<SectionRecord> records;
        for (const auto& found : model.find(channels, sampleRate)) records.push_back({found.start, found.end, found.label});
        return records;
    };
}

Library::Settings Library::defaultSettings(std::filesystem::path cacheDir, const std::filesystem::path& modelsDir)
{
    return {std::move(cacheDir),       stemSplitter(modelsDir),     beatTracker(modelsDir),
            analysis::kBeatModelVersion, keyDetector(modelsDir),   analysis::kKeyModelVersion,
            hasSectionModels(modelsDir) ? sectionFinder(modelsDir) : SectionFunction{},
            analysis::kSectionModelVersion, sixStemSplitter(modelsDir)};
}

Library::SplitFunction Library::stemSplitter(std::filesystem::path modelsDir)
{
    return [modelsDir = std::move(modelsDir)](const separation::Planar& mix, const std::function<bool(double)>& progress) {
        return separation::StemSplitter::split(mix, modelsDir, separation::DevicePreference::Auto,
                                               [&](int, double fraction) { return progress(fraction); });
    };
}

Library::SixSplitFunction Library::sixStemSplitter(std::filesystem::path modelsDir)
{
    return [modelsDir = std::move(modelsDir)](const separation::Planar& instrumental, const separation::Planar& other,
                                              const std::function<bool(double)>& progress) {
        return separation::StemSplitter::splitSix(instrumental, other, modelsDir, separation::DevicePreference::Auto, progress);
    };
}

std::filesystem::path Library::defaultCacheDir()
{
    wchar_t* base = nullptr;
    size_t length = 0;
    std::filesystem::path dir;
    if (_wdupenv_s(&base, &length, L"LOCALAPPDATA") == 0 && base != nullptr) dir = base;
    std::free(base);
    if (dir.empty()) dir = std::filesystem::temp_directory_path();
    return dir / "Sinter";
}

Library::Library(Settings settings) : settings_(std::move(settings))
{
    pending_ = 1;  // the initial load of saved songs
    worker_ = std::thread([this] { work(); });
}

Library::~Library()
{
    stop_ = true;
    wake_.fetch_add(1);
    wake_.notify_one();
    if (worker_.joinable()) worker_.join();
}

bool Library::import(const std::string& utf8Path)
{
    Request request{nextTicket_, utf8Path};
    pending_.fetch_add(1);
    if (!requests_.tryPush(std::move(request))) {
        pending_.fetch_sub(1);
        return false;
    }
    SongEntry entry;
    entry.ticket = nextTicket_++;
    entry.path = utf8Path;
    entry.title = utf8(fromUtf8(utf8Path).stem());
    songs_.push_back(std::move(entry));
    wake_.fetch_add(1);
    wake_.notify_one();
    return true;
}

bool Library::canSplitInSix(const SongEntry& song) const
{
    return settings_.splitSix && song.state == SongEntry::State::Ready && song.songId != 0 &&
           !song.splittingSix && song.stems.size() == kStemTypes.size();
}

bool Library::splitInSix(std::int64_t ticket)
{
    auto it = std::find_if(songs_.begin(), songs_.end(), [&](const SongEntry& e) { return e.ticket == ticket; });
    if (it == songs_.end() || !canSplitInSix(*it)) return false;
    Request request;
    request.ticket = ticket;
    request.path = it->path;
    request.songId = it->songId;
    request.splitSix = true;
    pending_.fetch_add(1);
    if (!requests_.tryPush(std::move(request))) {
        pending_.fetch_sub(1);
        return false;
    }
    it->splittingSix = true;  // until the worker reports
    it->progress = 0.0;
    it->sixError.clear();
    wake_.fetch_add(1);
    wake_.notify_one();
    return true;
}

bool Library::canRemove(const SongEntry& song) const
{
    return (song.state == SongEntry::State::Ready || song.state == SongEntry::State::Failed) && !song.splittingSix &&
           !song.removing;
}

bool Library::remove(std::int64_t ticket)
{
    auto it = std::find_if(songs_.begin(), songs_.end(), [&](const SongEntry& e) { return e.ticket == ticket; });
    if (it == songs_.end() || !canRemove(*it)) return false;
    if (it->songId == 0) {  // a failed import: nothing is stored; update() takes it off the list
        it->removing = true;
        return true;
    }
    Request request;
    request.ticket = ticket;
    request.songId = it->songId;
    request.remove = true;
    pending_.fetch_add(1);
    if (!requests_.tryPush(std::move(request))) {
        pending_.fetch_sub(1);
        return false;
    }
    it->removing = true;
    it->removeError.clear();
    wake_.fetch_add(1);
    wake_.notify_one();
    return true;
}

void Library::setOverrides(std::int64_t ticket, const Overrides& overrides)
{
    auto it = std::find_if(songs_.begin(), songs_.end(), [&](const SongEntry& e) { return e.ticket == ticket; });
    if (it == songs_.end() || it->songId == 0 || it->removing) return;
    it->overrides = overrides;
    applyFixes(*it);
    Request request;
    request.songId = it->songId;
    request.overrides = overrides;
    pending_.fetch_add(1);
    while (!requests_.tryPush(std::move(request))) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    wake_.fetch_add(1);
    wake_.notify_one();
}

void Library::update()
{
    std::erase_if(songs_, [](const SongEntry& e) { return e.removing && e.songId == 0; });
    Event event;
    while (events_.tryPop(event)) {
        SongEntry& in = event.entry;
        auto it = std::find_if(songs_.begin(), songs_.end(), [&](const SongEntry& e) { return e.ticket == in.ticket; });
        if (event.removed || !event.removeError.empty()) {
            if (it == songs_.end()) continue;
            if (event.removed) {
                songs_.erase(it);
            } else {
                it->removing = false;
                it->removeError = std::move(event.removeError);
            }
            continue;
        }
        // A song already in the list (same database id) is updated instead of listed twice.
        if (in.songId != 0) {
            auto same = std::find_if(songs_.begin(), songs_.end(), [&](const SongEntry& e) {
                return e.songId == in.songId && e.ticket != in.ticket;
            });
            if (same != songs_.end()) {
                in.ticket = same->ticket;
                in.removing = same->removing;
                *same = std::move(in);
                if (it != songs_.end()) songs_.erase(it);
                continue;
            }
        }
        if (it != songs_.end()) in.removing = it->removing;  // a removal may still be queued behind this
        if (it != songs_.end()) *it = std::move(in);
        else songs_.push_back(std::move(in));
    }

    const std::int64_t ticket = progressTicket_.load();
    for (auto& e : songs_)
        if (e.ticket == ticket && (e.state == SongEntry::State::Splitting || e.splittingSix)) e.progress = progress_.load();
}

std::filesystem::path Library::stemPath(const StemRecord& stem) const
{
    return settings_.cacheDir / std::filesystem::path(stem.file);
}

bool Library::busy() const { return pending_.load() > 0; }

void Library::send(const SongEntry& entry)
{
    send(Event{entry, false, {}});
}

void Library::send(Event event)
{
    while (!events_.tryPush(std::move(event))) {
        if (stop_) return;  // the UI is gone
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void Library::work()
{
    std::string dbError;
    std::unique_ptr<LibraryDb> db = LibraryDb::open(settings_.cacheDir / "library.db", dbError);
    sweepDeletedStems(settings_.cacheDir);

    // Saved songs first (tickets below zero, so they never clash with imports).
    std::vector<SongEntry> needAnalysis;
    if (db) {
        try {
            std::int64_t ticket = -1;
            for (const auto& song : db->allSongs()) {
                SongEntry e;
                e.ticket = ticket--;
                e.songId = song.id;
                e.path = song.path;
                e.hash = song.hash;
                e.title = song.title;
                e.durationSeconds = song.durationSeconds;
                e.addedAt = song.addedAt;
                e.stems = db->stems(song.id);
                e.fromCache = true;
                e.state = stemsUsable(settings_.cacheDir, e.stems) ? SongEntry::State::Ready : SongEntry::State::Failed;
                if (e.state == SongEntry::State::Failed) e.error = "stems missing or outdated: import the song again";
                const bool unmeasured = !std::all_of(e.stems.begin(), e.stems.end(), stemMeasured) ||
                                        !rolesSuggested(e.stems);
                if ((!loadAnalysis(*db, e) || unmeasured) && e.state == SongEntry::State::Ready)
                    needAnalysis.push_back(e);
                send(e);
            }
        } catch (const std::exception& e) {
            dbError = e.what();
        }
    }
    // Songs imported before beats, keys or features existed (or with older models) get them now.
    for (auto& e : needAnalysis) {
        if (stop_) break;
        ensureAnalysis(*db, e, nullptr);
        ensureStemMeasures(*db, e);
        ensureStemRoles(*db, e);
        e.state = SongEntry::State::Ready;
        send(e);
    }
    pending_.fetch_sub(1);

    while (!stop_) {
        const std::uint32_t seen = wake_.load();
        Request request;
        if (!requests_.tryPop(request)) {
            wake_.wait(seen);
            continue;
        }
        if (request.overrides) {
            if (db) {
                try {
                    db->setOverrides(request.songId, *request.overrides);
                } catch (const std::exception&) {
                    // Kept for this session in the entry; lost on restart. Nothing else to do here.
                }
            }
        } else if (request.remove) {
            processRemove(db.get(), dbError, request);
        } else if (request.splitSix) {
            if (db) processSix(*db, request);
        } else {
            process(db.get(), dbError, request);
        }
        pending_.fetch_sub(1);
    }
}

void Library::process(LibraryDb* db, const std::string& dbError, const Request& request)
{
    SongEntry e;
    e.ticket = request.ticket;
    e.path = request.path;
    e.title = utf8(fromUtf8(request.path).stem());
    auto fail = [&](const std::string& error) {
        e.state = SongEntry::State::Failed;
        e.error = error;
        send(e);
    };
    if (db == nullptr) return fail("library database unavailable: " + dbError);

    try {
        e.state = SongEntry::State::Checking;
        send(e);

        const auto file = fromUtf8(request.path);
        std::error_code ec;
        const auto size = static_cast<std::int64_t>(std::filesystem::file_size(file, ec));
        if (ec) return fail("file not found: " + request.path);
        const auto time = static_cast<std::int64_t>(std::filesystem::last_write_time(file, ec).time_since_epoch().count());

        // `audio`: the decoded song if there is one (else ensureAnalysis decodes it when needed).
        auto ready = [&](const SongRecord& song, std::vector<StemRecord> stems, bool fromCache, const AudioData* audio) {
            e.songId = song.id;
            e.hash = song.hash;
            e.title = song.title;
            e.durationSeconds = song.durationSeconds;
            if (const auto saved = db->findByHash(song.hash)) e.addedAt = saved->addedAt;
            e.stems = std::move(stems);
            e.fromCache = fromCache;
            ensureAnalysis(*db, e, audio);
            ensureStemMeasures(*db, e);
            ensureStemRoles(*db, e);
            e.state = SongEntry::State::Ready;
            send(e);
        };

        // 1. The same file as before: no decoding.
        if (auto song = db->findByFile(request.path, size, time)) {
            auto stems = db->stems(song->id);
            if (stemsUsable(settings_.cacheDir, stems)) return ready(*song, std::move(stems), true, nullptr);
        }

        // 2. Decode and hash: the same audio under another name or place?
        DecodeResult decoded = decodeAudioFile(request.path);
        if (!decoded.audio) return fail(decoded.error);
        SongRecord song;
        song.hash = hashAudio(*decoded.audio);
        song.path = request.path;
        song.fileSize = size;
        song.fileTime = time;
        song.title = e.title;
        song.durationSeconds = decoded.audio->durationSeconds();
        if (auto known = db->findByHash(song.hash)) {
            auto stems = db->stems(known->id);
            if (stemsUsable(settings_.cacheDir, stems)) {
                song.id = db->saveSong(song);  // remember the new path
                return ready(song, std::move(stems), true, decoded.audio.get());
            }
        }

        // 3. Split it.
        e.state = SongEntry::State::Splitting;
        e.durationSeconds = song.durationSeconds;
        progress_ = 0.0;
        progressTicket_ = e.ticket;
        send(e);
        AudioData mix = resample(*decoded.audio, 44100.0);
        decoded.audio.reset();
        if (mix.channels.size() == 1) mix.channels.push_back(mix.channels[0]);
        mix.channels.resize(2);
        auto stems = settings_.split(mix.channels, [this](double fraction) {
            progress_ = fraction;
            return !stop_.load();
        });
        progressTicket_ = 0;
        if (!stems) return fail("cancelled");

        auto records = writeStems(settings_.cacheDir, song.hash, *stems);
        song.id = db->saveSong(song);
        db->setStems(song.id, records);
        ready(song, std::move(records), false, &mix);
    } catch (const std::exception& ex) {
        progressTicket_ = 0;
        fail(ex.what());
    }
}

void Library::processRemove(LibraryDb* db, const std::string& dbError, const Request& request)
{
    Event event;
    event.entry.ticket = request.ticket;
    try {
        if (db == nullptr) throw std::runtime_error("library database unavailable: " + dbError);
        for (const auto& song : db->allSongs())
            if (song.id == request.songId)
                deleteStemFolder(settings_.cacheDir, song.hash, [&] { db->removeSong(song.id); });
        event.removed = true;
    } catch (const std::exception& e) {
        event.removeError = e.what();
    }
    send(std::move(event));
}

void Library::processSix(LibraryDb& db, const Request& request)
{
    SongEntry e;
    e.ticket = request.ticket;
    e.songId = request.songId;
    e.path = request.path;
    e.title = utf8(fromUtf8(request.path).stem());
    e.fromCache = true;
    // Back to Ready with whatever stems the song has now (the split's error, if any, in sixError).
    auto finish = [&](std::string error) {
        progressTicket_ = 0;
        e.stems = db.stems(e.songId);
        loadAnalysis(db, e);
        ensureStemMeasures(db, e);
        ensureStemRoles(db, e);
        e.sixError = std::move(error);
        e.splittingSix = false;
        e.state = SongEntry::State::Ready;
        send(e);
    };
    try {
        for (const auto& song : db.allSongs())
            if (song.id == e.songId) {
                e.hash = song.hash;
                e.title = song.title;
                e.durationSeconds = song.durationSeconds;
                e.addedAt = song.addedAt;
            }
        e.stems = db.stems(e.songId);
        loadAnalysis(db, e);
        if (!stemsUsable(settings_.cacheDir, e.stems) || hasSixStems(e.stems)) return finish({});
        e.state = SongEntry::State::Ready;  // still playable in 4 stems meanwhile
        e.splittingSix = true;
        progress_ = 0.0;
        progressTicket_ = e.ticket;
        send(e);

        // The stems as played (their stored gain applied).
        auto load = [&](const StemRecord& stem) {
            DecodeResult decoded = decodeAudioFile(utf8(stemPath(stem)));
            if (!decoded.audio || decoded.audio->channels.size() != 2)
                throw std::runtime_error("cannot read the " + stem.type + " stem: " + decoded.error);
            for (auto& channel : decoded.audio->channels)
                for (float& v : channel) v *= stem.gain;
            return std::move(decoded.audio->channels);
        };
        const separation::Planar vocals = load(e.stems[0]);
        separation::Planar other = load(e.stems[3]);
        const size_t length = vocals[0].size();

        // The song minus its vocals; if the original file is gone, its other stems add up to that.
        separation::Planar instrumental;
        if (DecodeResult decoded = decodeAudioFile(e.path); decoded.audio) {
            AudioData mix = resample(*decoded.audio, 44100.0);
            decoded.audio.reset();
            if (mix.channels.size() == 1) mix.channels.push_back(mix.channels[0]);
            mix.channels.resize(2);
            instrumental = std::move(mix.channels);
            for (size_t c = 0; c < 2; ++c) {
                instrumental[c].resize(length, 0.0f);
                for (size_t i = 0; i < length; ++i) instrumental[c][i] -= vocals[c][i];
            }
        } else {
            instrumental = other;
            for (size_t k = 1; k <= 2; ++k) {  // drums, bass
                const separation::Planar part = load(e.stems[k]);
                for (size_t c = 0; c < 2; ++c)
                    for (size_t i = 0; i < length && i < part[c].size(); ++i) instrumental[c][i] += part[c][i];
            }
        }
        for (auto& channel : other) channel.resize(length, 0.0f);

        auto six = settings_.splitSix(instrumental, other, [this](double fraction) {
            progress_ = fraction;
            return !stop_.load();
        });
        if (!six) return finish("cancelled");
        const auto folder = std::filesystem::path(e.stems[0].file).parent_path();
        const std::vector<StemRecord> added = writeSixStems(settings_.cacheDir, folder, *six);

        // Vocals, drums and bass stay (with their measures); every role is suggested again, as
        // the rule looks at all of a song's stems.
        std::vector<StemRecord> stems(e.stems.begin(), e.stems.begin() + 3);
        stems.insert(stems.end(), added.begin(), added.end());
        for (auto& stem : stems) stem.suggestedRole.reset();
        db.setStems(e.songId, stems);
        finish({});
    } catch (const std::exception& ex) {
        try {
            finish(ex.what());
        } catch (const std::exception&) {
            e.splittingSix = false;
            e.state = SongEntry::State::Failed;
            e.error = ex.what();
            send(e);
        }
    }
}

bool Library::beatsCurrent(const std::optional<BeatRecord>& beats) const
{
    return beats && beats->modelVersion == settings_.beatModelVersion;
}

bool Library::keyCurrent(const std::optional<KeyRecord>& key) const
{
    return key && key->modelVersion == settings_.keyModelVersion;
}

std::string Library::sectionsVersion() const
{
    // Section keys come from the key detector: a new key model finds the sections again too.
    return settings_.key ? settings_.sectionModelVersion + " + " + settings_.keyModelVersion : settings_.sectionModelVersion;
}

bool Library::sectionsCurrent(const std::optional<SectionsRecord>& sections) const
{
    return sections && sections->modelVersion == sectionsVersion();
}

void Library::findSectionKeys(std::vector<SectionRecord>& sections, const AudioData& audio) const
{
    if (!settings_.key) return;
    const auto length = audio.channels.empty() ? size_t{0} : audio.channels[0].size();
    for (auto& section : sections) {
        if (stop_) return;
        if (section.label == "silence" || section.end - section.start < kShortestKeyedSection) continue;
        const auto a = std::min(length, static_cast<size_t>(std::max(0.0, section.start) * audio.sampleRate));
        const auto b = std::min(length, static_cast<size_t>(std::max(0.0, section.end) * audio.sampleRate));
        if (b <= a) continue;
        separation::Planar part;
        for (const auto& channel : audio.channels)
            part.emplace_back(channel.begin() + static_cast<ptrdiff_t>(a), channel.begin() + static_cast<ptrdiff_t>(b));
        try {
            const KeyRecord found = settings_.key(part, audio.sampleRate);
            section.key = found.key;
            section.keyConfidence = found.confidence;
        } catch (const std::exception&) {
            // this section stays without a key; the song's key still stands
        }
    }
}

bool stemMeasured(const StemRecord& stem)
{
    return stem.loudness && stem.features && stem.features->version == analysis::kFeatureVersion;
}

void Library::ensureStemMeasures(LibraryDb& db, SongEntry& e)
{
    for (auto& stem : e.stems) {
        if (stemMeasured(stem) || stop_) continue;
        DecodeResult decoded = decodeAudioFile(utf8(stemPath(stem)));
        if (!decoded.audio) continue;  // tried again next start
        const AudioData& audio = *decoded.audio;
        // Each result is saved and kept in the entry; if saving fails it is measured again next start.
        if (!stem.loudness) {
            const auto lufs = dsp::integratedLoudness(audio.channels, audio.sampleRate);
            // The file was saved quieter by `gain` if it would clip: measure what is played.
            stem.loudness = lufs ? *lufs + 20.0 * std::log10(static_cast<double>(stem.gain)) : kSilentLoudness;
            try {
                db.setStemLoudness(e.songId, stem.type, *stem.loudness);
            } catch (const std::exception&) {
            }
        }
        if (!stem.features || stem.features->version != analysis::kFeatureVersion) {
            // Of the file as saved: summarize() applies the stem's gain.
            stem.features = analysis::measureFeatures(audio.channels, audio.sampleRate);
            try {
                db.setStemFeatures(e.songId, stem.type, *stem.features);
            } catch (const std::exception&) {
            }
        }
    }
}

void Library::ensureStemRoles(LibraryDb& db, SongEntry& e)
{
    // Only once every stem is measured (else suggested again next start, when they are).
    const bool measured = std::all_of(e.stems.begin(), e.stems.end(), stemMeasured);
    if (measured && !rolesSuggested(e.stems)) {
        // All at once: whether a melodic stem leads depends on the song's other stems.
        const std::vector<Role> suggested = suggestRoles(e.stems);
        for (size_t i = 0; i < e.stems.size(); ++i) {
            e.stems[i].suggestedRole = RoleSuggestion{suggested[i], kRoleRuleVersion};
            try {
                db.setStemRole(e.songId, e.stems[i].type, *e.stems[i].suggestedRole);
            } catch (const std::exception&) {
                // Kept in the entry; suggested again next start.
            }
        }
    }
    e.roles = applyRoleFixes(e.stems, e.overrides);
}

bool Library::loadAnalysis(const LibraryDb& db, SongEntry& e) const
{
    bool current = true;
    if (settings_.beats) {
        e.detectedBeats = db.beats(e.songId);
        if (!beatsCurrent(e.detectedBeats)) {
            e.detectedBeats.reset();
            current = false;
        }
    }
    if (settings_.key) {
        e.detectedKey = db.key(e.songId);
        if (!keyCurrent(e.detectedKey)) {
            e.detectedKey.reset();
            current = false;
        }
    }
    e.detectedSections = db.sections(e.songId);
    // Without the model (it is optional) the saved ones stay, whatever model found them: nothing
    // could replace them, and an open project would lose the sections it chose.
    if (settings_.sections && !sectionsCurrent(e.detectedSections)) {
        e.detectedSections.reset();
        current = false;
    }
    e.overrides = db.overrides(e.songId);
    applyFixes(e);
    return current;
}

void Library::ensureAnalysis(LibraryDb& db, SongEntry& e, const AudioData* audio)
{
    e.beatError.clear();
    e.keyError.clear();
    e.sectionError.clear();
    if (loadAnalysis(db, e)) return;

    e.state = SongEntry::State::Analyzing;
    send(e);
    AudioData loaded;
    try {
        if (audio == nullptr) {
            DecodeResult decoded = decodeAudioFile(e.path);
            if (decoded.audio) {
                loaded = std::move(*decoded.audio);
            } else {
                // The original file is gone: its stems add up to the song.
                for (const auto& stem : e.stems) {
                    DecodeResult part = decodeAudioFile(utf8(stemPath(stem)));
                    if (!part.audio || part.audio->channels.empty())
                        throw std::runtime_error("cannot read the song or its stems: " + decoded.error);
                    if (loaded.channels.empty()) {
                        loaded.sampleRate = part.audio->sampleRate;
                        loaded.channels.assign(part.audio->channels.size(),
                                               std::vector<float>(part.audio->channels[0].size(), 0.0f));
                    }
                    for (size_t c = 0; c < loaded.channels.size() && c < part.audio->channels.size(); ++c) {
                        const auto& in = part.audio->channels[c];
                        auto& out = loaded.channels[c];
                        for (size_t i = 0; i < out.size() && i < in.size(); ++i) out[i] += in[i] * stem.gain;
                    }
                }
                if (loaded.channels.empty()) throw std::runtime_error("cannot read the song: " + decoded.error);
            }
            audio = &loaded;
        }
    } catch (const std::exception& ex) {
        if (settings_.beats && !e.detectedBeats) e.beatError = std::string("beats: ") + ex.what();
        if (settings_.key && !e.detectedKey) e.keyError = std::string("key: ") + ex.what();
        if (settings_.sections && !e.detectedSections) e.sectionError = std::string("sections: ") + ex.what();
        return;
    }

    if (settings_.beats && !e.detectedBeats) {
        try {
            BeatRecord found = settings_.beats(audio->channels, audio->sampleRate);
            found.modelVersion = settings_.beatModelVersion;
            db.setBeats(e.songId, found);
            e.detectedBeats = std::move(found);
        } catch (const std::exception& ex) {
            e.beatError = std::string("beats: ") + ex.what();
        }
    }
    if (settings_.key && !e.detectedKey) {
        try {
            KeyRecord found = settings_.key(audio->channels, audio->sampleRate);
            found.modelVersion = settings_.keyModelVersion;
            db.setKey(e.songId, found);
            e.detectedKey = std::move(found);
        } catch (const std::exception& ex) {
            e.keyError = std::string("key: ") + ex.what();
        }
    }
    if (settings_.sections && !e.detectedSections && !stop_) {
        try {
            SectionsRecord found{settings_.sections(audio->channels, audio->sampleRate), sectionsVersion()};
            findSectionKeys(found.sections, *audio);
            db.setSections(e.songId, found);
            e.detectedSections = std::move(found);
        } catch (const std::exception& ex) {
            e.sectionError = std::string("sections: ") + ex.what();
        }
    }
    applyFixes(e);
}

}  // namespace sinter::library
