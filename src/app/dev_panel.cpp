#include "app/dev_panel.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"
#include "audio/audio_output.h"
#include "audio/player.h"
#include "dsp/beat_warp.h"
#include "dsp/key_shift.h"
#include "audio/tone_generator.h"
#include "common/realtime_guard.h"

#include <SDL3/SDL.h>

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sinter {

namespace {

std::string formatTime(double seconds)
{
    const int total = static_cast<int>(std::floor(std::max(0.0, seconds)));
    char text[32];
    std::snprintf(text, sizeof(text), "%d:%02d", total / 60, total % 60);
    return text;
}

const ImVec4 kErrorColor{1.0f, 0.4f, 0.4f, 1.0f};

// Development layout: the models are read from the source tree (the real app ships them later).
const std::filesystem::path kRepo = SINTER_SOURCE_DIR;

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::vector<Player::Click> clicksFor(const library::BeatRecord& beats)
{
    std::vector<Player::Click> clicks;
    clicks.reserve(beats.beats.size());
    for (const double t : beats.beats) clicks.push_back({t, false});
    for (const auto i : beats.downbeats) clicks[static_cast<size_t>(i)].beatOne = true;
    return clicks;
}

} // namespace

DevPanel::DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player, LockedPlayer& locked,
                   std::string audioError)
    : window_(window), audio_(audio), tone_(tone), player_(player), locked_(locked), audioError_(std::move(audioError)),
      library_(library::Library::defaultSettings(library::Library::defaultCacheDir(), kRepo / "models"))
{
    tone_.setVolume(toneVolume_);
}

void DevPanel::draw()
{
    {
        std::lock_guard lock(chosenMutex_);
        if (!chosenFile_.empty()) {
            player_.load(chosenFile_);
            chosenFile_.clear();
        }
        for (const auto& path : chosenImports_) library_.import(path);
        chosenImports_.clear();
    }

    ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    if (!audioError_.empty()) {
        ImGui::TextColored(kErrorColor, "Audio device error: %s", audioError_.c_str());
    } else {
        drawPlayer();
        ImGui::Separator();
        drawLibrary();
        ImGui::Separator();
        drawLock();
        ImGui::Separator();
        drawTone();
        ImGui::Separator();
        drawDevice();
    }
    ImGui::Separator();
    ImGui::Text("UI: %.1f FPS", ImGui::GetIO().Framerate);
    ImGui::End();
}

void DevPanel::drawPlayer()
{
    const Player::Status s = player_.status();

    ImGui::TextDisabled("Song");
    ImGui::BeginDisabled(player_.isLoading());
    if (ImGui::Button("Open song...")) openFileDialog();
    ImGui::EndDisabled();
    ImGui::SameLine();
    switch (s.state) {
    case Player::State::Empty:   ImGui::TextUnformatted("No song loaded"); break;
    case Player::State::Loading: ImGui::Text("Loading %s ...", s.fileName.c_str()); break;
    case Player::State::Ready:   ImGui::TextUnformatted(s.fileName.c_str()); break;
    case Player::State::Failed:  ImGui::TextColored(kErrorColor, "Could not load"); break;
    }
    if (!s.error.empty()) ImGui::TextColored(kErrorColor, "%s", s.error.c_str());

    const bool hasSong = s.durationSeconds > 0.0;
    ImGui::BeginDisabled(!hasSong);
    if (ImGui::Button(s.playing ? "Pause" : "Play")) s.playing ? player_.pause() : player_.play();
    ImGui::SameLine();
    if (ImGui::Button("Stop")) player_.stop();
    ImGui::SameLine();

    // Position bar: drag to scrub, the jump happens on release (one fade, not one per frame).
    const bool dragging = seekDrag_ >= 0.0f;
    float shown = dragging ? seekDrag_ : static_cast<float>(s.positionSeconds);
    const std::string label = formatTime(shown) + " / " + formatTime(s.durationSeconds);
    ImGui::SetNextItemWidth(320.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::SliderFloat("##position", &shown, 0.0f, static_cast<float>(std::max(s.durationSeconds, 0.001)),
                           label.c_str(), ImGuiSliderFlags_NoInput))
        seekDrag_ = shown;
    if (ImGui::IsItemActivated()) seekDrag_ = shown;
    if (ImGui::IsItemDeactivated()) {
        if (seekDrag_ >= 0.0f) player_.seek(seekDrag_);
        seekDrag_ = -1.0f;
    }
    ImGui::EndDisabled();
}

void DevPanel::drawLibrary()
{
    library_.update();

    ImGui::TextDisabled("Library");
    if (ImGui::Button("Import songs...")) openImportDialog();
    ImGui::SetItemTooltip("Splits each song into vocals, drums, bass and other (BS-RoFormer + htdemucs_ft)\n"
                          "and finds every beat and Beat 1 (Beat This!) and the key (drone). Songs already done load instantly.");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", utf8(library::Library::defaultCacheDir()).c_str());

    using State = library::SongEntry::State;
    const auto& songs = library_.songs();
    if (songs.empty()) {
        ImGui::TextUnformatted("No songs yet.");
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("songs", 6, flags)) return;
    ImGui::TableSetupColumn("Song", ImGuiTableColumnFlags_WidthFixed, 260.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Length");
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 200.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Beats");
    ImGui::TableSetupColumn("Key");
    ImGui::TableSetupColumn("Play");
    ImGui::TableHeadersRow();
    for (const auto& song : songs) {
        ImGui::PushID(static_cast<int>(song.ticket));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(song.title.c_str());
        ImGui::SetItemTooltip("%s", song.path.c_str());
        ImGui::TableNextColumn();
        if (song.durationSeconds > 0.0) ImGui::TextUnformatted(formatTime(song.durationSeconds).c_str());
        ImGui::TableNextColumn();
        switch (song.state) {
        case State::Queued:    ImGui::TextUnformatted("queued"); break;
        case State::Checking:  ImGui::TextUnformatted("checking..."); break;
        case State::Analyzing: ImGui::TextUnformatted("finding beats and key..."); break;
        case State::Splitting: ImGui::ProgressBar(static_cast<float>(song.progress), ImVec2(-1.0f, 0.0f), "splitting"); break;
        case State::Ready:     ImGui::TextUnformatted(song.fromCache ? "ready (cached)" : "ready"); break;
        case State::Failed:
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.error.c_str());
            break;
        }
        ImGui::TableNextColumn();
        if (song.beats) {
            const double bpm = analysis::medianBpm(song.beats->beats);
            ImGui::Text("%.1f BPM", bpm);
            ImGui::SetItemTooltip("%zu beats, %zu Beat 1s (%s)", song.beats->beats.size(), song.beats->downbeats.size(),
                                  song.beats->modelVersion.c_str());
        } else if (!song.beatError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.beatError.c_str());
        }
        ImGui::TableNextColumn();
        if (song.key) {
            const auto& k = *song.key;
            if (k.confidence < 0.3f) ImGui::TextDisabled("%s?", analysis::keyName(k.key).c_str());
            else ImGui::TextUnformatted(analysis::keyName(k.key).c_str());
            // Runner-up keys
            std::array<int, 24> order{};
            for (int i = 0; i < 24; ++i) order[static_cast<size_t>(i)] = i;
            std::sort(order.begin(), order.end(), [&](int a, int b) {
                return k.probabilities[static_cast<size_t>(a)] > k.probabilities[static_cast<size_t>(b)];
            });
            ImGui::SetItemTooltip("%.0f%% sure (2nd: %s %.0f%%, 3rd: %s %.0f%%)\ntuning %+.0f cents from A440\n%s",
                                  100.0 * k.confidence, analysis::keyName(order[1]).c_str(),
                                  100.0 * k.probabilities[static_cast<size_t>(order[1])],
                                  analysis::keyName(order[2]).c_str(),
                                  100.0 * k.probabilities[static_cast<size_t>(order[2])], k.tuningCents,
                                  k.modelVersion.c_str());
        } else if (!song.keyError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.keyError.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(player_.isLoading());
        if (ImGui::SmallButton("mix")) player_.load(song.path);
        if (song.beats) {
            ImGui::SameLine();
            if (ImGui::SmallButton("mix + clicks"))
                player_.load(song.path, 1.0f, [clicks = clicksFor(*song.beats)](AudioData& a) { addClicks(a, clicks); });
            ImGui::SetItemTooltip("The song with a click on every beat; Beat 1 clicks are higher and louder.");
        }
        if (song.key) {
            ImGui::SameLine();
            if (ImGui::SmallButton("mix + key tone"))
                player_.load(song.path, 1.0f, [key = song.key->key, cents = song.key->tuningCents](AudioData& a) {
                    addKeyTone(a, key, cents);
                });
            ImGui::SetItemTooltip("The song with a quiet chord of its detected key underneath.\n"
                                  "If the key is right, the chord blends in; if wrong, it clashes.");
        }
        if (song.state == State::Ready)
            for (const auto& stem : song.stems) {
                ImGui::SameLine();
                if (ImGui::SmallButton(stem.type.c_str())) player_.load(utf8(library_.stemPath(stem)), stem.gain);
            }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::EndTable();
}

namespace {

// How a part follows the master song: tempo factor, stretch and key shift.
struct LockPlan {
    double masterBpm = 0.0, partBpm = 0.0;
    double perMaster = 1.0;  // part beats per master beat (0.5 half time, 2 double time)
    double stretch = 1.0;    // > 1: the part plays faster
    int keyShift = 0;        // semitones, without tuning
    double transpose = 0.0;  // semitones, with tuning
};

LockPlan lockPlan(const library::SongEntry& master, const library::SongEntry& part)
{
    LockPlan p;
    p.masterBpm = analysis::medianBpm(master.beats->beats);
    p.partBpm = analysis::medianBpm(part.beats->beats);
    p.perMaster = dsp::halfOrDoubleTime(p.partBpm, p.masterBpm);
    p.stretch = dsp::stretchRatio(p.partBpm, p.masterBpm, p.perMaster);
    if (master.key && part.key) {
        p.keyShift = dsp::keyShiftSemitones(part.key->key, master.key->key);
        p.transpose = dsp::transposeSemitones(part.key->key, part.key->tuningCents, master.key->key, master.key->tuningCents);
    }
    return p;
}

// Decodes a file into a part locked to the master grid (background thread; throws on failure).
PartSource lockedPart(const std::string& path, float gain, const library::BeatRecord& beats, double perMaster,
                      double transpose)
{
    DecodeResult decoded = decodeAudioFile(path);
    if (!decoded.audio) throw std::runtime_error(decoded.error);
    PartSource part;
    part.channels = std::move(decoded.audio->channels);
    part.sampleRate = decoded.audio->sampleRate;
    part.gain = gain;
    const auto cleaned = dsp::cleanBeats(beats.beats, beats.downbeats.empty() ? 0 : beats.downbeats.front());
    part.warp = dsp::BeatWarp(cleaned.beats, cleaned.firstDownbeat, perMaster);
    part.transposeSemitones = transpose;
    return part;
}

} // namespace

void DevPanel::drawLock()
{
    using State = library::SongEntry::State;
    ImGui::TextDisabled("Lock test");
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("Plays a stem of one song at another song's tempo and key, with clicks on the master grid.\n"
                          "Starts one bar early: four count-in clicks, then the loud click is Beat 1 of both songs.");

    std::vector<const library::SongEntry*> ready;
    for (const auto& song : library_.songs())
        if (song.state == State::Ready && song.beats && song.beats->beats.size() >= 2) ready.push_back(&song);
    if (ready.size() < 1) {
        ImGui::TextUnformatted("Import a song first (needs stems and beats).");
        return;
    }
    auto find = [&](std::int64_t ticket) -> const library::SongEntry* {
        for (const auto* song : ready)
            if (song->ticket == ticket) return song;
        return nullptr;
    };
    auto songCombo = [&](const char* label, std::int64_t& ticket) {
        const auto* chosen = find(ticket);
        ImGui::SetNextItemWidth(260.0f * ImGui::GetStyle().FontScaleDpi);
        if (ImGui::BeginCombo(label, chosen ? chosen->title.c_str() : "choose...")) {
            for (const auto* song : ready)
                if (ImGui::Selectable(song->title.c_str(), song == chosen)) ticket = song->ticket;
            ImGui::EndCombo();
        }
    };
    songCombo("master song (tempo, key)", lockMaster_);
    songCombo("part song", lockPart_);
    const auto* master = find(lockMaster_);
    const auto* part = find(lockPart_);
    if (part) {
        lockStem_ = std::clamp(lockStem_, 0, std::max(0, static_cast<int>(part->stems.size()) - 1));
        for (int i = 0; i < static_cast<int>(part->stems.size()); ++i) {
            if (i > 0) ImGui::SameLine();
            ImGui::RadioButton(part->stems[static_cast<size_t>(i)].type.c_str(), &lockStem_, i);
        }
    }
    ImGui::Checkbox("with the master's mix", &lockWithMix_);
    ImGui::SameLine();
    ImGui::Checkbox("clicks", &lockClicks_);

    if (master && part && !part->stems.empty()) {
        const LockPlan plan = lockPlan(*master, *part);
        ImGui::Text("%.1f BPM -> %.1f BPM%s (stretch x%.3f), key %s -> %s: %+d semitones (%+.2f with tuning)",
                    plan.partBpm, plan.masterBpm,
                    plan.perMaster == 0.5 ? " half time" : plan.perMaster == 2.0 ? " double time" : "", plan.stretch,
                    part->key ? analysis::keyName(part->key->key).c_str() : "?",
                    master->key ? analysis::keyName(master->key->key).c_str() : "?", plan.keyShift, plan.transpose);

        const bool loading = lockLoading_.valid();
        ImGui::BeginDisabled(loading);
        if (ImGui::Button(loading ? "loading..." : "Play locked")) {
            lockError_.clear();
            const auto& stem = part->stems[static_cast<size_t>(lockStem_)];
            lockLoading_ = std::async(std::launch::async,
                [plan, clicks = lockClicks_, withMix = lockWithMix_, stemPath = utf8(library_.stemPath(stem)),
                 stemGain = stem.gain, partBeats = *part->beats, masterPath = master->path, masterBeats = *master->beats] {
                    LockedPlayer::Setup setup;
                    setup.masterBpm = plan.masterBpm;
                    setup.clicks = clicks;
                    setup.parts.push_back(lockedPart(stemPath, stemGain, partBeats, plan.perMaster, plan.transpose));
                    if (withMix) setup.parts.push_back(lockedPart(masterPath, 0.5f, masterBeats, 1.0, 0.0));
                    return setup;
                });
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop##locked")) locked_.stop();

    if (lockLoading_.valid() && lockLoading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            player_.pause();  // one thing at a time
            locked_.start(lockLoading_.get());
        } catch (const std::exception& e) {
            lockError_ = e.what();
        }
    }
    const auto status = locked_.status();
    if (status.playing) {
        const double beat = status.masterBeat;
        const auto whole = static_cast<long long>(std::floor(beat));
        ImGui::SameLine();
        ImGui::Text("bar %lld beat %lld%s", whole >= 0 ? whole / 4 + 1 : 0LL, ((whole % 4) + 4) % 4 + 1,
                    whole < 0 ? " (count-in)" : "");
    }
    if (status.underruns > 0) ImGui::TextColored(kErrorColor, "%d underruns (the worker fell behind)", status.underruns);
    if (!lockError_.empty()) ImGui::TextColored(kErrorColor, "%s", lockError_.c_str());
}

void DevPanel::openImportDialog()
{
    static const SDL_DialogFileFilter filters[] = {
        {"Audio files", "mp3;wav;flac;ogg;aif;aiff"},
        {"All files", "*"},
    };
    SDL_ShowOpenFileDialog(&DevPanel::onImportChosen, this, window_, filters, 2, nullptr, true);
}

void DevPanel::onImportChosen(void* userdata, const char* const* files, int)
{
    if (files == nullptr) return; // error or cancelled
    auto* self = static_cast<DevPanel*>(userdata);
    std::lock_guard lock(self->chosenMutex_);
    for (; *files != nullptr; ++files) self->chosenImports_.emplace_back(*files); // UTF-8
}

void DevPanel::drawTone()
{
    ImGui::TextDisabled("Test tone");
    if (ImGui::Button(toneOn_ ? "Stop tone" : "Play tone (440 Hz)")) {
        toneOn_ = !toneOn_;
        tone_.setOn(toneOn_);
    }
    if (ImGui::SliderFloat("Volume", &toneVolume_, 0.0f, 1.0f)) tone_.setVolume(toneVolume_);
}

void DevPanel::drawDevice()
{
    const auto info = audio_.deviceInfo();
    ImGui::TextDisabled("Device");
    ImGui::Text("Device: %s", info.name.c_str());
    ImGui::Text("Driver: %s", info.type.c_str());
    ImGui::Text("Sample rate: %.0f Hz", info.sampleRate);
    ImGui::Text("Buffer: %d samples (output latency ~%.1f ms)", info.bufferSize, info.outputLatencyMs);

    if (rt::kGuardEnabled) {
        ImGui::Separator();
        ImGui::TextDisabled("Debug");
        if (ImGui::Button("Trigger guard test")) audio_.triggerRealtimeGuardTest();
        ImGui::SetItemTooltip("Makes the audio code allocate once. The realtime guard should stop the app.");
    }
}

void DevPanel::openFileDialog()
{
    static const SDL_DialogFileFilter filters[] = {
        {"Audio files", "mp3;wav;flac;ogg;aif;aiff"},
        {"All files", "*"},
    };
    SDL_ShowOpenFileDialog(&DevPanel::onFileChosen, this, window_, filters, 2, nullptr, false);
}

void DevPanel::onFileChosen(void* userdata, const char* const* files, int)
{
    if (files == nullptr || files[0] == nullptr) return; // error or cancelled
    auto* self = static_cast<DevPanel*>(userdata);
    std::lock_guard lock(self->chosenMutex_);
    self->chosenFile_ = files[0]; // UTF-8
}

} // namespace sinter
