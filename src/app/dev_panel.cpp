#include "app/dev_panel.h"

#include "analysis/beat_tracker.h"
#include "analysis/features.h"
#include "analysis/key_detector.h"
#include "analysis/section_finder.h"
#include "audio/audio_output.h"
#include "audio/player.h"
#include "dsp/beat_warp.h"
#include "dsp/key_shift.h"
#include "dsp/loudness.h"
#include "library/fit_part.h"
#include "library/overrides.h"
#include "library/roles.h"
#include "library/stem_cache.h"
#include "library/suggestions.h"
#include "audio/tone_generator.h"
#include "common/realtime_guard.h"

#include <SDL3/SDL.h>

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <optional>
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

static_assert(ui::kVisualSlots == Mixer::kSlots, "one visual band per mixer slot");

// The visuals' colour for a slot's role.
std::array<float, 3> roleColour(library::Role role)
{
    switch (role) {
    case library::Role::Groove: return {1.0f, 0.42f, 0.22f};   // orange
    case library::Role::LowEnd: return {0.62f, 0.32f, 1.0f};   // violet
    case library::Role::Lead: return {0.25f, 0.85f, 1.0f};     // cyan
    case library::Role::Texture: return {0.35f, 1.0f, 0.55f};  // green
    }
    return {1.0f, 1.0f, 1.0f};
}

} // namespace

DevPanel::DevPanel(SDL_Window* window, AudioOutput& audio, ToneGenerator& tone, Player& player, Mixer& mixer,
                   std::string audioError)
    : window_(window), audio_(audio), tone_(tone), player_(player), mixer_(mixer), audioError_(std::move(audioError)),
      library_(library::Library::defaultSettings(library::Library::defaultCacheDir(), kRepo / "models"))
{
    tone_.setVolume(toneVolume_);
    for (const library::Role role : library::kRoles) addSlot(role);  // one slot per role to start with
}

void DevPanel::draw()
{
    updateSync();
    updateHoldKeys();
    {
        std::lock_guard lock(chosenMutex_);
        if (!chosenFile_.empty()) {
            player_.load(chosenFile_);
            chosenFile_.clear();
        }
        for (const auto& path : chosenImports_) library_.import(path);
        chosenImports_.clear();
    }

    // As large as its content, but never past the app window's edges: the rest scrolls.
    const ImGuiViewport* view = ImGui::GetMainViewport();
    const float scale = ImGui::GetStyle().FontScaleDpi;
    const ImVec2 room(view->WorkPos.x + view->WorkSize.x - panelPos_.x, view->WorkPos.y + view->WorkSize.y - panelPos_.y);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(std::max(room.x, 300.0f * scale), std::max(room.y, 200.0f * scale)));
    ImGui::Begin("Sinter", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_HorizontalScrollbar);
    panelPos_ = ImGui::GetWindowPos();
    if (!audioError_.empty()) {
        ImGui::TextColored(kErrorColor, "Audio device error: %s", audioError_.c_str());
    } else {
        drawProject();
        ImGui::Separator();
        drawPlayer();
        ImGui::Separator();
        drawLibrary();
        ImGui::Separator();
        drawMixer();
        ImGui::Separator();
        drawTone();
        ImGui::Separator();
        drawDevice();
    }
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Credits")) {
        // The models Sinter runs, and their terms (docs/DESIGN.md, model weight licences).
        ImGui::TextUnformatted("Song sections: SongFormer (code and weights CC BY 4.0), with its two encoders:");
        ImGui::TextUnformatted("  MuQ (weights CC BY-NC 4.0, non-commercial) and MusicFM (non-commercial weights).");
        ImGui::TextUnformatted("  Sinter is free and non-commercial, which these terms allow with this credit.");
        ImGui::TextUnformatted("Stems: BS-RoFormer (viperx checkpoint) and HT Demucs fine-tuned (MIT).");
        ImGui::TextUnformatted("Beats and Beat 1: Beat This! (MIT). Key: drone v2 (MIT).");
        ImGui::TextUnformatted("Time-stretch and pitch: Signalsmith Stretch (MIT).");
    }
    ImGui::Separator();
    ImGui::Text("UI: %.1f FPS", ImGui::GetIO().Framerate);
    ImGui::SameLine();
    ImGui::Checkbox("Visuals", &visualsOn_);
    ImGui::SameLine();
    ImGui::TextDisabled("(%s)", visualsStatus_.c_str());
    ImGui::SetItemTooltip("The background pulses on every beat (a ring on Beat 1); one band per slot rises with its level.");
    ImGui::End();

    map_.draw(library_);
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

namespace {

// One drop-down per stem with its role ("drums: Groove"): blue when the user chose it, "auto" puts
// the suggestion back.
void drawStemRoles(library::Library& library, const library::SongEntry& song, const ImVec4& fixedColor)
{
    for (size_t i = 0; i < song.stems.size() && i < song.roles.size(); ++i) {
        const auto& stem = song.stems[i];
        const library::Role role = song.roles[i];
        const library::Role suggested = stem.suggestedRole ? stem.suggestedRole->role : library::typeRole(stem.type);
        const bool fixed = song.overrides.role(stem.type).has_value();
        if (i > 0) ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        const std::string label = stem.type + ": " + library::roleLabel(role);
        if (fixed) ImGui::PushStyleColor(ImGuiCol_Text, fixedColor);
        ImGui::SetNextItemWidth(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + 2.0f * ImGui::GetStyle().FramePadding.x);
        const bool open = ImGui::BeginCombo("##role", label.c_str());
        if (fixed) ImGui::PopStyleColor();
        ImGui::SetItemTooltip("What this stem does in a mix. %s\nThe suggestion: %s",
                              fixed ? "Chosen by hand (blue)." : "Suggested by the app.", library::roleLabel(suggested));
        if (open) {
            library::Overrides o = song.overrides;
            if (ImGui::Selectable((std::string("auto (") + library::roleLabel(suggested) + ")").c_str(), !fixed)) {
                o.setRole(stem.type, std::nullopt);
                library.setOverrides(song.ticket, o);
            }
            for (const library::Role r : library::kRoles)
                if (ImGui::Selectable(library::roleLabel(r), fixed && role == r)) {
                    o.setRole(stem.type, r);
                    library.setOverrides(song.ticket, o);
                }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
}

}  // namespace

void DevPanel::drawLibrary()
{
    library_.update();
    updateProject();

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
    // The list scrolls on its own, both ways, so a long library leaves the rest of the panel in
    // reach. It ends at the app window's right edge: its scrollbars are always in view.
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiViewport* view = ImGui::GetMainViewport();
    const float edge = view->WorkPos.x + view->WorkSize.x - panelPos_.x - 2.0f * style.WindowPadding.x - style.ScrollbarSize;
    const ImVec2 listSize(std::max(edge, 250.0f * style.FontScaleDpi), std::max(view->WorkSize.y * 0.35f, 150.0f * style.FontScaleDpi));
    if (!ImGui::BeginTable("songs", 9, flags | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY, listSize)) return;
    ImGui::TableSetupScrollFreeze(0, 1);  // the column names stay
    ImGui::TableSetupColumn("Song", ImGuiTableColumnFlags_WidthFixed, 260.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Length");
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 200.0f * ImGui::GetStyle().FontScaleDpi);
    ImGui::TableSetupColumn("Beats");
    ImGui::TableSetupColumn("Key");
    ImGui::TableSetupColumn("Sections");
    ImGui::TableSetupColumn("Roles");
    ImGui::TableSetupColumn("Play");
    ImGui::TableSetupColumn("Delete");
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
        case State::Ready:
            if (song.splittingSix) {
                ImGui::ProgressBar(static_cast<float>(song.progress), ImVec2(-1.0f, 0.0f), "splitting in 6");
                ImGui::SetItemTooltip("htdemucs_6s on the GPU: guitar and piano out of \"other\".\n"
                                      "The song plays in 4 stems meanwhile.");
                break;
            }
            ImGui::TextUnformatted(song.fromCache ? "ready (cached)" : "ready");
            if (song.stems.size() > library::kStemTypes.size()) {
                ImGui::SameLine();
                ImGui::TextDisabled("6 stems");
            } else if (library_.canSplitInSix(song)) {
                ImGui::SameLine();
                if (ImGui::SmallButton("split in 6")) library_.splitInSix(song.ticket);
                ImGui::SetItemTooltip("Also separate guitar and piano (htdemucs_6s, about a minute on the GPU).\n"
                                      "They are taken out of \"other\": the stems still add up to the song.\n"
                                      "Adds about half again to this song's cache.");
            }
            if (!song.sixError.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(kErrorColor, "6-stem split failed");
                ImGui::SetItemTooltip("%s", song.sixError.c_str());
            }
            break;
        case State::Failed:
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.error.c_str());
            break;
        }
        ImGui::TableNextColumn();
        const ImVec4 fixedColor{0.5f, 0.8f, 1.0f, 1.0f};  // values changed by a manual fix
        if (song.beats) {
            const double bpm = analysis::medianBpm(song.beats->beats);
            const bool fixed = song.overrides.beatOneShift != 0 || song.overrides.tempoScale != 0;
            if (fixed) ImGui::TextColored(fixedColor, "%.1f BPM", bpm);
            else ImGui::Text("%.1f BPM", bpm);
            ImGui::SetItemTooltip("%zu beats, %zu Beat 1s (%s)%s", song.beats->beats.size(), song.beats->downbeats.size(),
                                  song.beats->modelVersion.c_str(), fixed ? "\nfixed by hand (blue)" : "");
            if (const auto q = analysis::beatQuality(song.beats->beats, song.beats->downbeats); q.shaky) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "check");
                ImGui::SetItemTooltip(
                    "The beats may be off: %.0f%% of bars do not have %d beats, %.0f%% of beat gaps are uneven.\n"
                    "Songs without a steady beat (free tempo, live, rubato) can drift in the mixer.\n"
                    "Listen with the clicks on and fix Beat 1 / tempo by hand if needed.",
                    100.0 * q.irregularBars, q.beatsPerBar, 100.0 * q.oddGaps);
            }
            // Manual fixes: Beat 1 a beat earlier / later, double / half tempo, back to as detected.
            library::Overrides o = song.overrides;
            bool changed = false;
            ImGui::SameLine();
            if (ImGui::SmallButton("<1")) { --o.beatOneShift; changed = true; }
            ImGui::SetItemTooltip("Beat 1 one beat earlier");
            ImGui::SameLine();
            if (ImGui::SmallButton("1>")) { ++o.beatOneShift; changed = true; }
            ImGui::SetItemTooltip("Beat 1 one beat later");
            ImGui::SameLine();
            ImGui::BeginDisabled(o.tempoScale >= 1);
            if (ImGui::SmallButton("x2")) { ++o.tempoScale; changed = true; }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Double tempo: a beat between every two beats");
            ImGui::SameLine();
            ImGui::BeginDisabled(o.tempoScale <= -1);
            if (ImGui::SmallButton("/2")) { --o.tempoScale; changed = true; }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Half tempo: every other beat, keeping Beat 1");
            if (!song.overrides.empty()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("reset")) { o = {}; changed = true; }
                ImGui::SetItemTooltip("Undo all manual fixes (beats, key, sections and roles): back to what the analysis found");
            }
            if (changed) library_.setOverrides(song.ticket, o);
        } else if (!song.beatError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.beatError.c_str());
        }
        ImGui::TableNextColumn();
        if (song.key) {
            const auto& k = *song.key;
            // The key is a drop-down: pick another key to fix a wrong guess.
            const bool keyFixed = song.overrides.key.has_value();
            const std::string keyLabel = analysis::keyName(k.key) + (!keyFixed && k.confidence < 0.3f ? "?" : "");
            ImGui::PushStyleColor(ImGuiCol_Text, keyFixed ? fixedColor
                                                 : k.confidence < 0.3f ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)
                                                                       : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::SetNextItemWidth(120.0f * ImGui::GetStyle().FontScaleDpi);
            const bool open = ImGui::BeginCombo("##key", keyLabel.c_str(), ImGuiComboFlags_HeightLarge);
            ImGui::PopStyleColor();
            if (open) {
                library::Overrides o = song.overrides;
                const int detected = song.detectedKey ? song.detectedKey->key : -1;
                if (ImGui::Selectable(("as detected (" + analysis::keyName(detected) + ")").c_str(), !keyFixed)) {
                    o.key.reset();
                    library_.setOverrides(song.ticket, o);
                }
                for (int i = 0; i < 24; ++i)
                    if (ImGui::Selectable(analysis::keyName(i).c_str(), keyFixed && k.key == i)) {
                        o.key = i;
                        library_.setOverrides(song.ticket, o);
                    }
                ImGui::EndCombo();
            }
            // Runner-up keys
            std::array<int, 24> order{};
            for (int i = 0; i < 24; ++i) order[static_cast<size_t>(i)] = i;
            std::sort(order.begin(), order.end(), [&](int a, int b) {
                return k.probabilities[static_cast<size_t>(a)] > k.probabilities[static_cast<size_t>(b)];
            });
            ImGui::SetItemTooltip("%s%.0f%% sure (2nd: %s %.0f%%, 3rd: %s %.0f%%)\ntuning %+.0f cents from A440\n%s",
                                  keyFixed ? "fixed by hand (blue); the analysis was " : "",
                                  100.0 * (song.detectedKey ? song.detectedKey->confidence : k.confidence), analysis::keyName(order[1]).c_str(),
                                  100.0 * k.probabilities[static_cast<size_t>(order[1])],
                                  analysis::keyName(order[2]).c_str(),
                                  100.0 * k.probabilities[static_cast<size_t>(order[2])], k.tuningCents,
                                  k.modelVersion.c_str());
        } else if (!song.keyError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.keyError.c_str());
        }
        ImGui::TableNextColumn();
        if (!song.sections.empty() && song.beats) {
            const bool fixed = !song.overrides.sections.empty();
            if (fixed) ImGui::PushStyleColor(ImGuiCol_Text, fixedColor);
            if (ImGui::SmallButton((std::to_string(song.sections.size()) + " sections").c_str())) ImGui::OpenPopup("sections");
            if (fixed) ImGui::PopStyleColor();
            ImGui::SetItemTooltip("See and fix the sections%s", fixed ? "\nfixed by hand (blue)" : "");
            if (ImGui::BeginPopup("sections")) {
                drawSectionEditor(song);
                ImGui::EndPopup();
            }
        } else if (!song.sectionError.empty()) {
            ImGui::TextColored(kErrorColor, "failed");
            ImGui::SetItemTooltip("%s", song.sectionError.c_str());
        }
        ImGui::TableNextColumn();
        if (song.state == State::Ready && song.songId != 0) drawStemRoles(library_, song, fixedColor);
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
        ImGui::TableNextColumn();
        drawDeleteSong(song);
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
// White, orange or red: how a part's stretch will sound.
ImVec4 stretchColor(dsp::StretchQuality q)
{
    switch (q) {
    case dsp::StretchQuality::Clean:   return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    case dsp::StretchQuality::Audible: return {1.0f, 0.7f, 0.25f, 1.0f};
    case dsp::StretchQuality::Heavy:   break;
    }
    return {1.0f, 0.35f, 0.35f, 1.0f};
}

const char* stretchHint(dsp::StretchQuality q)
{
    switch (q) {
    case dsp::StretchQuality::Clean:   return "clean";
    case dsp::StretchQuality::Audible: return "audible: usually fine for drums and bass, vocals sound processed";
    case dsp::StretchQuality::Heavy:   break;
    }
    return "heavy: likely to sound processed";
}

struct SlotRequest {  // what the loader needs for one slot
    std::string path;
    float gain = 1.0f;
    float matchGain = 1.0f;
    library::BeatRecord beats;
    double perMaster = 1.0;
    double transpose = 0.0;
    std::optional<PartSource::SectionLoop> loop;
};

// The warp a part follows: its cleaned beats, master beat 0 on its first Beat 1.
dsp::BeatWarp lockedWarp(const library::BeatRecord& beats, double perMaster)
{
    const auto cleaned = dsp::cleanBeats(beats.beats, beats.downbeats.empty() ? 0 : beats.downbeats.front());
    return dsp::BeatWarp(cleaned.beats, cleaned.firstDownbeat, perMaster);
}

// A song's section as a loop on its part's bar grid; nullopt for the whole song (-1).
std::optional<PartSource::SectionLoop> slotLoop(const library::SongEntry& song, int section, double perMaster)
{
    if (section < 0 || section >= static_cast<int>(song.sections.size()) || !song.beats) return std::nullopt;
    const auto& s = song.sections[static_cast<size_t>(section)];
    return sectionLoop(lockedWarp(*song.beats, perMaster), s.start, s.end, 4);
}

std::string sectionName(const library::SongSection& s)
{
    return s.label + " (bars " + std::to_string(s.startBar + 1) + "-" + std::to_string(s.endBar) + ")";
}

PartSource lockedPart(const std::string& path, float gain, float matchGain, const library::BeatRecord& beats,
                      double perMaster, double transpose, std::optional<PartSource::SectionLoop> loop)
{
    DecodeResult decoded = decodeAudioFile(path);
    if (!decoded.audio) throw std::runtime_error(decoded.error);
    PartSource part;
    part.channels = std::move(decoded.audio->channels);
    part.sampleRate = decoded.audio->sampleRate;
    part.gain = gain;
    part.matchGain = matchGain;
    part.warp = lockedWarp(beats, perMaster);
    part.transposeSemitones = transpose;
    part.loop = loop;
    return part;
}

using SlotRequests = std::array<std::optional<SlotRequest>, Mixer::kSlots>;

// Decodes every slot's stem (background thread; throws on failure).
Mixer::Setup loadSetup(const SlotRequests& requests, double masterBpm)
{
    Mixer::Setup setup;
    setup.masterBpm = masterBpm;
    for (size_t s = 0; s < requests.size(); ++s)
        if (const auto& r = requests[s])
            setup.slots[s] = lockedPart(r->path, r->gain, r->matchGain, r->beats, r->perMaster, r->transpose, r->loop);
    return setup;
}

float stemMatchGain(const library::StemRecord& stem)
{
    return stem.loudness ? dsp::matchGain(*stem.loudness) : 1.0f;  // unmeasured: as it is
}

// One stem's energy over [start, end) as a table cell, with its band balance in the tooltip.
void featureCell(const library::StemRecord& stem, double start, double end)
{
    if (!stem.features) {
        ImGui::TextDisabled("...");
        ImGui::SetItemTooltip("%s: not measured yet", stem.type.c_str());
        return;
    }
    const analysis::FeatureSummary s = analysis::summarize(*stem.features, start, end, stem.gain);
    if (s.silent()) {
        ImGui::TextDisabled("silent");
        return;
    }
    ImGui::Text("%5.1f", s.energyDb);
    if (ImGui::BeginItemTooltip()) {
        ImGui::Text("%s: %.1f dB, share of energy per band", stem.type.c_str(), s.energyDb);
        const float scale = ImGui::GetStyle().FontScaleDpi;
        ImGui::PlotHistogram("##bands", s.balance.data(), analysis::kFeatureBands, 0, nullptr, 0.0f, 1.0f,
                             ImVec2(240.0f * scale, 80.0f * scale));
        for (int b = 0; b < analysis::kFeatureBands; ++b)
            ImGui::Text("from %5.0f Hz  %4.1f%%", analysis::kFeatureBandStarts[static_cast<size_t>(b)],
                        100.0 * s.balance[static_cast<size_t>(b)]);
        ImGui::EndTooltip();
    }
}

} // namespace

void DevPanel::drawDeleteSong(const library::SongEntry& song)
{
    if (song.removing) {
        ImGui::TextDisabled("deleting...");
        return;
    }
    // The master song gives a playing mix its tempo and key; loads and exports read stem files.
    const bool master = song.ticket == mixMaster_ && mixer_.playing();
    const bool reading = mixLoading_.valid() || exporter_.status().state == Exporter::State::Running;
    const bool busy = !library_.canRemove(song);
    ImGui::BeginDisabled(master || reading || busy);
    if (ImGui::SmallButton("delete")) ImGui::OpenPopup("Delete song?");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (busy) ImGui::SetTooltip("Wait until this song is done.");
        else if (master) ImGui::SetTooltip("This is the master song: stop the mixer first.");
        else if (reading) ImGui::SetTooltip("Wait until the mix has loaded or the export is done.");
        else ImGui::SetTooltip("Delete this song from Sinter. Your original file stays.");
    }
    if (!song.removeError.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(kErrorColor, "not deleted");
        ImGui::SetItemTooltip("Nothing was deleted: %s", song.removeError.c_str());
    }
    if (!ImGui::BeginPopupModal("Delete song?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("Delete \"%s\" from Sinter?", song.title.c_str());
    ImGui::TextUnformatted("This deletes its stems, beats, key, sections and your fixes. It cannot be undone.");
    ImGui::TextUnformatted("Your original music file stays. To use it again, import it again (a full split).");
    for (const auto& slot : mixSlots_)
        if (slot.used && slot.ticket == song.ticket) {
            ImGui::TextUnformatted("Mixer slots that use it become empty.");
            break;
        }
    if (ImGui::Button("Delete") && !(master || reading || busy)) {
        // Emptied slots go silent at the next bar line, as with any change made while playing.
        if (library_.remove(song.ticket)) {
            for (auto& slot : mixSlots_)
                if (slot.ticket == song.ticket) {
                    slot.ticket = 0;
                    slot.section = -1;
                }
            if (mixMaster_ == song.ticket) mixMaster_ = 0;
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::SetItemDefaultFocus();
    ImGui::EndPopup();
}

void DevPanel::drawSectionEditor(const library::SongEntry& song)
{
    // Edits work on (first bar, label) per section and are saved as the song's hand-edited
    // section list, which replaces the detected one until reset.
    std::vector<int> starts;
    std::vector<std::string> labels;
    for (const auto& s : song.sections) {
        starts.push_back(s.startBar);
        labels.push_back(s.label);
    }
    bool changed = false;
    static const std::vector<std::string> kLabels = analysis::SectionConfig{}.labels;

    ImGui::TextDisabled("%s%s", song.detectedSections ? song.detectedSections->modelVersion.c_str() : "",
                        song.overrides.sections.empty() ? "" : ", fixed by hand");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit;
    // Per stem: the section's energy in dB (hover for its frequency balance).
    if (ImGui::BeginTable("section list", 5 + static_cast<int>(song.stems.size()), flags)) {
        ImGui::TableSetupColumn("Bars");
        ImGui::TableSetupColumn("Time");
        ImGui::TableSetupColumn("Label");
        ImGui::TableSetupColumn("Key");
        for (const auto& stem : song.stems) ImGui::TableSetupColumn(stem.type.c_str());
        ImGui::TableSetupColumn("Fix");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < song.sections.size(); ++i) {
            const auto& s = song.sections[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%3d-%-3d", s.startBar + 1, s.endBar);
            ImGui::TableNextColumn();
            if (ImGui::SmallButton((formatTime(s.start) + "-" + formatTime(s.end)).c_str())) player_.seek(s.start);
            ImGui::SetItemTooltip("Jump the player to this section (play the song with \"mix\" first)");
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(110.0f * ImGui::GetStyle().FontScaleDpi);
            if (ImGui::BeginCombo("##label", s.label.c_str())) {
                for (const auto& label : kLabels)
                    if (ImGui::Selectable(label.c_str(), label == s.label)) {
                        labels[i] = label;
                        changed = true;
                    }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn();
            if (s.key) ImGui::Text("%s%s", analysis::keyName(*s.key).c_str(), s.keyConfidence < 0.3f ? "?" : "");
            for (const auto& stem : song.stems) {
                ImGui::TableNextColumn();
                featureCell(stem, s.start, s.end);
            }
            ImGui::TableNextColumn();
            if (i > 0) {  // move this section's start (the boundary before it) by a bar
                ImGui::BeginDisabled(starts[i] - 1 <= starts[i - 1]);
                if (ImGui::SmallButton("<")) { --starts[i]; changed = true; }
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("Start one bar earlier");
                ImGui::SameLine();
                ImGui::BeginDisabled(starts[i] + 1 >= s.endBar);
                if (ImGui::SmallButton(">")) { ++starts[i]; changed = true; }
                ImGui::EndDisabled();
                ImGui::SetItemTooltip("Start one bar later");
                ImGui::SameLine();
            }
            ImGui::BeginDisabled(s.endBar - s.startBar < 2);
            if (ImGui::SmallButton("split")) {
                starts.insert(starts.begin() + static_cast<ptrdiff_t>(i) + 1, (s.startBar + s.endBar) / 2);
                labels.insert(labels.begin() + static_cast<ptrdiff_t>(i) + 1, s.label);
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Split in two at the middle bar");
            if (i + 1 < song.sections.size()) {
                ImGui::SameLine();
                if (ImGui::SmallButton("merge")) {
                    starts.erase(starts.begin() + static_cast<ptrdiff_t>(i) + 1);
                    labels.erase(labels.begin() + static_cast<ptrdiff_t>(i) + 1);
                    changed = true;
                }
                ImGui::SetItemTooltip("Join with the next section (keeps this label)");
            }
            ImGui::PopID();
        }
        // The whole song, to compare the sections with.
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("whole song");
        ImGui::TableNextColumn();
        for (const auto& stem : song.stems) {
            ImGui::TableNextColumn();
            featureCell(stem, 0.0, song.durationSeconds);
        }
        ImGui::EndTable();
    }
    if (!song.overrides.sections.empty() && ImGui::Button("Back to detected sections")) {
        library::Overrides o = song.overrides;
        o.sections.clear();
        library_.setOverrides(song.ticket, o);
    }
    if (changed) {
        std::vector<double> barStarts;
        for (const auto d : song.beats->downbeats) barStarts.push_back(song.beats->beats[static_cast<size_t>(d)]);
        library::Overrides o = song.overrides;
        o.sections = library::sectionFixesOnBars(starts, labels, barStarts);
        library_.setOverrides(song.ticket, o);
    }
}

void DevPanel::drawSlotFit(const library::SongEntry& master, int slotIndex)
{
    // This slot's part against the master and the other unmuted, filled slots.
    std::optional<analysis::FitPart> part;
    std::vector<analysis::FitPart> others;
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto& slot = mixSlots_[static_cast<size_t>(s)];
        const library::SongEntry* song = nullptr;
        for (const auto& e : library_.songs())
            if (slot.ticket != 0 && e.ticket == slot.ticket) song = &e;
        if (!song) continue;
        auto p = library::fitPart(*song, slot.stem, slot.section);
        if (s == slotIndex) part = p;
        else if (!slot.mute) others.push_back(p);
    }
    if (!part) return;
    const analysis::FitScore f = analysis::fitScore(*part, library::fitMaster(master), others);
    const ImVec4 color = f.total >= 0.75 ? ImVec4(0.45f, 0.9f, 0.45f, 1.0f)
                       : f.total >= 0.5  ? ImGui::GetStyleColorVec4(ImGuiCol_Text)
                                         : ImVec4(1.0f, 0.55f, 0.35f, 1.0f);
    ImGui::TextColored(color, "fit %.2f", f.total);
    const analysis::FitWeights w;
    ImGui::SetItemTooltip("How well this part fits the master song and the other slots (1 = best).\n"
                          "tempo  %.2f  (x%.2f stretch, weight %.0f%%)\n"
                          "key    %.2f  (%+d semitones, weight %.0f%%%s)\n"
                          "energy %.2f  (weight %.0f%%)\n"
                          "clash  %.2f  (1 = no frequency overlap, weight %.0f%%)",
                          f.tempo, f.stretch, 100.0 * w.tempo, f.key, f.keyShift, 100.0 * w.key,
                          part->pitched ? "" : ", left out for drums", f.energy, 100.0 * w.energy, f.clash,
                          100.0 * w.clash);
}

void DevPanel::drawSlotSuggestions(const library::SongEntry& master, int slotIndex)
{
    // The other unmuted, filled slots are the mix; their stems are not suggested again.
    std::vector<library::PartRef> mix, playing;
    const library::Role role = mixSlots_[static_cast<size_t>(slotIndex)].role;
    std::string key = std::to_string(slotIndex) + "|" + std::string(library::roleKey(role)) + "|" + std::to_string(master.ticket) + "|" +
                      std::to_string(library_.songs().size());
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto& slot = mixSlots_[static_cast<size_t>(s)];
        key += "|" + std::to_string(slot.ticket) + "," + std::to_string(slot.stem) + "," + std::to_string(slot.section) +
               "," + (slot.mute ? "m" : "");
        if (s == slotIndex || slot.ticket == 0) continue;
        playing.push_back({slot.ticket, slot.stem, slot.section});
        if (!slot.mute) mix.push_back(playing.back());
    }
    if (key != suggestionsFor_) {  // worked out again only when the mix changes
        suggestions_ = library::suggest(library_.songs(), master, mix, playing, 5,
                                        mixSlots_[static_cast<size_t>(slotIndex)].role);
        suggestionsFor_ = key;
    }

    ImGui::TextDisabled("Best parts for slot %d: %s first, then the rest (fit with the master and the other unmuted slots)",
                        slotIndex + 1, library::roleLabel(role));
    if (suggestions_.empty()) ImGui::TextUnformatted("Nothing to suggest yet.");
    for (size_t i = 0; i < suggestions_.size(); ++i) {
        const auto& sug = suggestions_[i];
        if (!sug.roleMatch && (i == 0 || suggestions_[i - 1].roleMatch)) ImGui::SeparatorText("other roles");
        const library::SongEntry* song = nullptr;
        for (const auto& e : library_.songs())
            if (e.ticket == sug.part.ticket) song = &e;
        if (!song || sug.part.stem >= static_cast<int>(song->stems.size())) continue;
        std::string label = std::to_string(sug.score.total).substr(0, 4) + "  " + song->title + ": " +
                            song->stems[static_cast<size_t>(sug.part.stem)].type;
        if (!sug.roleMatch) label += std::string(" (") + library::roleLabel(library::stemRole(*song, sug.part.stem)) + ")";
        if (sug.part.section >= 0 && sug.part.section < static_cast<int>(song->sections.size()))
            label += ", " + sectionName(song->sections[static_cast<size_t>(sug.part.section)]);
        else
            label += ", whole song";
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(label.c_str())) {
            auto& slot = mixSlots_[static_cast<size_t>(slotIndex)];
            slot.ticket = sug.part.ticket;
            slot.stem = sug.part.stem;
            slot.section = sug.part.section;
            ImGui::CloseCurrentPopup();
        }
        const auto& f = sug.score;
        ImGui::SetItemTooltip("tempo %.2f  key %.2f  energy %.2f  clash %.2f\n(x%.2f stretch, %+d semitones)", f.tempo, f.key,
                              f.energy, f.clash, f.stretch, f.keyShift);
        ImGui::PopID();
    }
}

void DevPanel::addSlot(library::Role role)
{
    for (int s = 0; s < Mixer::kSlots; ++s) {
        auto& slot = mixSlots_[static_cast<size_t>(s)];
        if (slot.used || slot.swapLoading.valid()) continue;  // a removed slot still decoding stays out
        slot.used = true;
        slot.role = role;
        slot.ticket = 0;
        slot.wanted = {};
        slot.stem = 0;
        slot.section = -1;
        slot.gain = 1.0f;
        slot.mute = false;
        slot.playingTicket = 0;
        slot.playingStem = -1;
        slot.playingSection = -1;
        mixer_.setGain(s, slot.gain);
        mixer_.setMute(s, slot.mute);
        return;
    }
}

void DevPanel::removeSlot(int slotIndex)
{
    auto& slot = mixSlots_[static_cast<size_t>(slotIndex)];
    if (mixer_.playing()) mixer_.remove(slotIndex);  // fades out now and frees the part
    slot.used = false;
    slot.ticket = 0;
    slot.wanted = {};
    slot.section = -1;
    slot.playingTicket = 0;
    slot.playingStem = -1;
    slot.playingSection = -1;
}

void DevPanel::drawMixer()
{
    using State = library::SongEntry::State;
    ImGui::TextDisabled("Mixer");
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("Slots grouped by role (groove, low end, lead, texture), up to %d, each a stem from any\n"
                          "song, locked to the master song's tempo and key. Stems of the slot's role are shown in\n"
                          "colour and suggested first; any stem can still be picked.\n"
                          "Starts one bar early: four count-in clicks, then the loud click is Beat 1 of every song.\n"
                          "Colours show how much a song must stretch: white within 20%%, orange 20-40%%, red beyond.\n"
                          "While playing, changing a slot swaps it in at the next bar line.\n"
                          "A slot can play one section of its song over and over; changing sections\n"
                          "lands on the next phrase line (every 4 or 8 bars).\n"
                          "x removes a slot (a playing one fades out at once).", Mixer::kSlots);

    std::vector<const library::SongEntry*> ready;
    for (const auto& song : library_.songs())
        if (song.state == State::Ready && song.beats && song.beats->beats.size() >= 2 && !song.stems.empty())
            ready.push_back(&song);
    if (ready.empty()) {
        ImGui::TextUnformatted("Import a song first (needs stems and beats).");
        return;
    }
    auto find = [&](std::int64_t ticket) -> const library::SongEntry* {
        for (const auto* song : ready)
            if (song->ticket == ticket) return song;
        return nullptr;
    };
    const float comboWidth = 260.0f * ImGui::GetStyle().FontScaleDpi;

    // Master song.
    const auto* master = find(mixMaster_);
    const bool playing = mixer_.playing();
    ImGui::SetNextItemWidth(comboWidth);
    ImGui::BeginDisabled(playing);
    if (ImGui::BeginCombo("master song (tempo, key)", master ? master->title.c_str() : "choose...")) {
        for (const auto* song : ready)
            if (ImGui::Selectable(song->title.c_str(), song == master)) mixMaster_ = song->ticket;
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (playing) ImGui::SetItemTooltip("Stop to change the master song.");
    master = find(mixMaster_);

    // Slots, grouped by role.
    bool anySlot = false;
    int removeAt = -1;  // removed after the loop
    const ImVec4 roleColor{0.55f, 0.85f, 1.0f, 1.0f};  // stems of the slot's role
    auto drawSlot = [&](int s) {
        auto& slot = mixSlots_[static_cast<size_t>(s)];
        ImGui::PushID(s);
        const auto* song = find(slot.ticket);
        if (!song) slot.ticket = 0;
        const std::string missing = slot.wanted.song.hash.empty() ? "(empty)" : "missing song: " + slot.wanted.song.title;
        if (ImGui::SmallButton("x")) removeAt = s;
        ImGui::SetItemTooltip("Remove this slot%s", playing ? " (fades out now)" : "");
        ImGui::SameLine();
        ImGui::Text("slot %d", s + 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(comboWidth);
        ImGui::BeginDisabled(!master);
        if (ImGui::BeginCombo("##song", song ? song->title.c_str() : missing.c_str())) {
            if (ImGui::Selectable("(empty)", !song)) {
                slot.ticket = 0;
                slot.wanted.song = {};
                slot.wanted.stem.clear();
                slot.wanted.section.reset();
            }
            for (const auto* candidate : ready) {
                const double stretch = master ? lockPlan(*master, *candidate).stretch : 1.0;
                const auto quality = dsp::stretchQuality(stretch);
                ImGui::PushStyleColor(ImGuiCol_Text, stretchColor(quality));
                if (ImGui::Selectable(candidate->title.c_str(), candidate == song)) {
                    if (slot.ticket != candidate->ticket) {
                        slot.section = -1;  // another song's sections
                        // Its first stem of the slot's role, if it has one.
                        for (int i = 0; i < static_cast<int>(candidate->stems.size()); ++i)
                            if (library::stemRole(*candidate, i) == slot.role) {
                                slot.stem = i;
                                break;
                            }
                    }
                    slot.ticket = candidate->ticket;
                }
                ImGui::PopStyleColor();
                ImGui::SetItemTooltip("stretch x%.2f: %s", stretch, stretchHint(quality));
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        song = find(slot.ticket);
        if (song) {
            anySlot = true;
            slot.stem = std::clamp(slot.stem, 0, static_cast<int>(song->stems.size()) - 1);
            if (slot.section >= static_cast<int>(song->sections.size())) slot.section = -1;
            for (int i = 0; i < static_cast<int>(song->stems.size()); ++i) {
                ImGui::SameLine();
                const library::Role role = library::stemRole(*song, i);
                const bool match = role == slot.role;
                if (match) ImGui::PushStyleColor(ImGuiCol_Text, roleColor);
                ImGui::RadioButton(song->stems[static_cast<size_t>(i)].type.c_str(), &slot.stem, i);
                if (match) ImGui::PopStyleColor();
                ImGui::SetItemTooltip("%s%s", library::roleLabel(role), match ? ": this slot's role" : "");
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f * ImGui::GetStyle().FontScaleDpi);
        if (ImGui::SliderFloat("##gain", &slot.gain, 0.0f, 1.5f, "gain %.2f")) mixer_.setGain(s, slot.gain);
        if (song) {
            const auto& stem = song->stems[static_cast<size_t>(slot.stem)];
            if (stem.loudness && *stem.loudness > -100.0)
                ImGui::SetItemTooltip("%s is %.1f LUFS: matched %+.1f dB", stem.type.c_str(), *stem.loudness,
                                      20.0 * std::log10(stemMatchGain(stem)));
            else
                ImGui::SetItemTooltip("%s: %s", stem.type.c_str(), stem.loudness ? "silent, not matched" : "not measured yet");
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("mute", &slot.mute)) mixer_.setMute(s, slot.mute);
        if (master && song) {
            ImGui::SameLine();
            drawSlotFit(*master, s);
        }
        if (master) {
            ImGui::SameLine();
            if (ImGui::SmallButton("suggest")) ImGui::OpenPopup("suggestions");
            ImGui::SetItemTooltip("The library's best parts for this slot: %s parts first, then the others,\n"
                                  "each by fit with the master and the other slots", library::roleLabel(slot.role));
            if (ImGui::BeginPopup("suggestions")) {
                drawSlotSuggestions(*master, s);
                ImGui::EndPopup();
            }
        }

        // Swap while playing: load the new choice, then hand it to the mixer for the next bar.
        const std::int64_t wantTicket = song ? song->ticket : 0;
        const int wantStem = song ? slot.stem : -1;
        const int wantSection = song ? slot.section : -1;
        if (playing && master && !slot.swapLoading.valid() &&
            (wantTicket != slot.playingTicket || wantStem != slot.playingStem)) {
            slot.playingTicket = wantTicket;
            slot.playingStem = wantStem;
            slot.playingSection = wantSection;
            std::optional<SlotRequest> request;
            if (song) {
                const auto& stem = song->stems[static_cast<size_t>(slot.stem)];
                const LockPlan plan = lockPlan(*master, *song);
                request = SlotRequest{utf8(library_.stemPath(stem)), stem.gain, stemMatchGain(stem), *song->beats,
                                      plan.perMaster, plan.transpose, slotLoop(*song, slot.section, plan.perMaster)};
            }
            slot.swapLoading = std::async(std::launch::async, [request]() -> std::optional<PartSource> {
                if (!request) return std::nullopt;
                return lockedPart(request->path, request->gain, request->matchGain, request->beats, request->perMaster,
                                  request->transpose, request->loop);
            });
        } else if (playing && master && song && !slot.swapLoading.valid() && wantSection != slot.playingSection) {
            // Same part, another section: moves there at the next phrase line.
            if (mixer_.setSection(s, slotLoop(*song, slot.section, lockPlan(*master, *song).perMaster)))
                slot.playingSection = wantSection;
        }
        if (slot.swapLoading.valid() && slot.swapLoading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                mixer_.swap(s, slot.swapLoading.get());
            } catch (const std::exception& e) {
                mixError_ = e.what();
            }
        }
        const double swapBeat = mixer_.pendingSwapBeat(s);
        if (slot.swapLoading.valid()) {
            ImGui::SameLine();
            ImGui::TextDisabled("loading swap...");
        } else if (!std::isnan(swapBeat)) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "swap at bar %d", static_cast<int>(swapBeat) / 4 + 1);
        }
        if (const double sectionBeat = mixer_.pendingSectionBeat(s); !std::isnan(sectionBeat)) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "section at bar %d", static_cast<int>(sectionBeat) / 4 + 1);
        }
        if (song && master) {
            // Which part of the song: all of it, or one section over and over.
            ImGui::TextUnformatted("       ");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(comboWidth);
            const std::string current = slot.section < 0 ? "whole song" : sectionName(song->sections[static_cast<size_t>(slot.section)]);
            ImGui::BeginDisabled(song->sections.empty());
            if (ImGui::BeginCombo("##section", current.c_str())) {
                if (ImGui::Selectable("whole song", slot.section < 0)) slot.section = -1;
                for (int i = 0; i < static_cast<int>(song->sections.size()); ++i)
                    if (ImGui::Selectable(sectionName(song->sections[static_cast<size_t>(i)]).c_str(), slot.section == i))
                        slot.section = i;
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            ImGui::SetItemTooltip(song->sections.empty() ? "This song has no sections yet."
                                                         : "Play the whole song, or one section of it over and over.");
            ImGui::SameLine();
            const LockPlan plan = lockPlan(*master, *song);
            ImGui::TextColored(stretchColor(dsp::stretchQuality(plan.stretch)),
                               "%.1f -> %.1f BPM%s (x%.3f), %s -> %s: %+d semitones (%+.2f with tuning)",
                               plan.partBpm, plan.masterBpm,
                               plan.perMaster == 0.5 ? " half time" : plan.perMaster == 2.0 ? " double time" : "",
                                plan.stretch, song->key ? analysis::keyName(song->key->key).c_str() : "?",
                                master->key ? analysis::keyName(master->key->key).c_str() : "?", plan.keyShift,
                                plan.transpose);
        }
        ImGui::PopID();
    };
    int used = 0;
    for (const auto& slot : mixSlots_) used += slot.used ? 1 : 0;
    for (const library::Role role : library::kRoles) {
        ImGui::PushID(static_cast<int>(role) + 1000);
        ImGui::SeparatorText(library::roleLabel(role));
        for (int s = 0; s < Mixer::kSlots; ++s) {
            const auto& slot = mixSlots_[static_cast<size_t>(s)];
            if (slot.used && slot.role == role) drawSlot(s);
        }
        ImGui::BeginDisabled(used >= Mixer::kSlots);
        if (ImGui::SmallButton("+ slot")) addSlot(role);
        ImGui::EndDisabled();
        if (used >= Mixer::kSlots) ImGui::SetItemTooltip("All %d slots are in use: remove one first.", Mixer::kSlots);
        else ImGui::SetItemTooltip("Add a %s slot", library::roleLabel(role));
        ImGui::PopID();
    }
    if (removeAt >= 0) removeSlot(removeAt);
    // Swaps still decoding for removed slots: dropped when ready.
    for (auto& slot : mixSlots_)
        if (!slot.used && slot.swapLoading.valid() &&
            slot.swapLoading.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                slot.swapLoading.get();
            } catch (const std::exception&) {
            }
        }

    // The whole mix to one kind of section: every slot whose song has one moves to its first.
    {
        std::vector<std::string> labels;
        for (const auto& slot : mixSlots_)
            if (const auto* song = find(slot.ticket))
                for (const auto& section : song->sections)
                    if (std::find(labels.begin(), labels.end(), section.label) == labels.end()) labels.push_back(section.label);
        ImGui::TextUnformatted("Sections:");
        ImGui::SameLine();
        if (ImGui::SmallButton("whole songs"))
            for (auto& slot : mixSlots_) slot.section = -1;
        ImGui::SetItemTooltip("Every slot plays its whole song again");
        for (const auto& label : labels) {
            ImGui::SameLine();
            if (ImGui::SmallButton(label.c_str()))
                for (auto& slot : mixSlots_)
                    if (const auto* song = find(slot.ticket))
                        for (int i = 0; i < static_cast<int>(song->sections.size()); ++i)
                            if (song->sections[static_cast<size_t>(i)].label == label) {
                                slot.section = i;
                                break;
                            }
            ImGui::SetItemTooltip("Every slot whose song has a %s plays its first one", label.c_str());
        }
        ImGui::SameLine();
        ImGui::TextDisabled("| phrase");
        for (const int bars : {4, 8}) {
            ImGui::SameLine();
            if (ImGui::RadioButton((std::to_string(bars) + " bars").c_str(), &mixPhraseBars_, bars)) mixer_.setPhraseBars(bars);
        }
    }

    // Transport.
    const bool loading = mixLoading_.valid();
    auto makeRequests = [&] {  // the stem each slot has chosen now
        SlotRequests requests;
        for (int s = 0; s < Mixer::kSlots; ++s) {
            const auto& slot = mixSlots_[static_cast<size_t>(s)];
            const auto* song = slot.used ? find(slot.ticket) : nullptr;
            if (!song) continue;
            const auto& stem = song->stems[static_cast<size_t>(slot.stem)];
            const LockPlan plan = lockPlan(*master, *song);
            requests[static_cast<size_t>(s)] =
                SlotRequest{utf8(library_.stemPath(stem)), stem.gain, stemMatchGain(stem), *song->beats,
                            plan.perMaster, plan.transpose, slotLoop(*song, slot.section, plan.perMaster)};
        }
        return requests;
    };
    ImGui::BeginDisabled(loading || !master || !anySlot);
    if (ImGui::Button(loading ? "loading...###mixerPlay" : "Play###mixerPlay")) {  // the song player has a "Play" too
        mixError_.clear();
        const SlotRequests requests = makeRequests();
        for (int s = 0; s < Mixer::kSlots; ++s) {  // what this start plays, so later changes become swaps
            auto& slot = mixSlots_[static_cast<size_t>(s)];
            const bool filled = requests[static_cast<size_t>(s)].has_value();
            slot.playingTicket = filled ? slot.ticket : 0;
            slot.playingStem = filled ? slot.stem : -1;
            slot.playingSection = filled ? slot.section : -1;
        }
        mixer_.setPhraseBars(mixPhraseBars_);
        mixLoading_ = std::async(std::launch::async, [requests, bpm = analysis::medianBpm(master->beats->beats)] {
            return loadSetup(requests, bpm);
        });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Stop##mixer")) mixer_.stop();
    ImGui::SameLine();
    if (ImGui::Checkbox("clicks##mixer", &mixClicks_)) mixer_.setClicks(mixClicks_);
    ImGui::SameLine();
    if (ImGui::Checkbox("matched loudness", &mixMatched_)) mixer_.setMatched(mixMatched_);
    ImGui::SetItemTooltip("On: every part is brought to the same loudness (%.0f LUFS) before its fader.\n"
                          "Off: raw, each stem as loud as it is in its song.", dsp::kMatchTargetLufs);

    if (mixLoading_.valid() && mixLoading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            player_.pause();  // one thing at a time
            Mixer::Setup setup = mixLoading_.get();
            for (int s = 0; s < Mixer::kSlots; ++s)  // removed while loading
                if (!mixSlots_[static_cast<size_t>(s)].used) setup.slots[static_cast<size_t>(s)].reset();
            mixer_.start(std::move(setup));
        } catch (const std::exception& e) {
            mixError_ = e.what();
        }
    }

    // Position, meter, limiter.
    const auto status = mixer_.status();
    const float dt = ImGui::GetIO().DeltaTime;
    meterPeak_ = std::max(status.peak, meterPeak_ * std::pow(0.05f, dt));  // falls 26 dB per second
    const float reductionDb = -20.0f * std::log10(std::max(status.limiterGain, 1e-6f));
    meterReduction_ = std::max(reductionDb, meterReduction_ - 10.0f * dt);  // the light fades out slowly
    if (status.playing) {
        const auto whole = static_cast<long long>(std::floor(status.masterBeat));
        ImGui::SameLine();
        ImGui::Text("bar %lld beat %lld%s", whole >= 0 ? whole / 4 + 1 : 0LL, ((whole % 4) + 4) % 4 + 1,
                    whole < 0 ? " (count-in)" : "");
    }
    const float peakDb = 20.0f * std::log10(std::max(meterPeak_, 1e-6f));
    char label[32];
    std::snprintf(label, sizeof(label), "%.1f dBFS", peakDb);
    ImGui::ProgressBar(std::clamp((peakDb + 60.0f) / 60.0f, 0.0f, 1.0f), ImVec2(comboWidth, 0.0f), label);
    ImGui::SameLine();
    if (meterReduction_ > 0.1f) ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "limiting %.1f dB", meterReduction_);
    else ImGui::TextDisabled("limiter idle");
    if (status.underruns > 0) ImGui::TextColored(kErrorColor, "%d underruns (the worker fell behind)", status.underruns);
    if (!mixError_.empty()) ImGui::TextColored(kErrorColor, "%s", mixError_.c_str());
    drawSync();
    drawHoldEffects();
    drawRecorder();
    drawExport(master && anySlot, [&] {
        ExportJob job;
        std::vector<std::string> titles;
        for (int s = 0; s < Mixer::kSlots; ++s) {
            const auto& slot = mixSlots_[static_cast<size_t>(s)];
            job.gains[static_cast<size_t>(s)] = slot.gain;
            job.mutes[static_cast<size_t>(s)] = slot.mute;
            const auto* song = slot.used ? find(slot.ticket) : nullptr;
            if (song && !slot.mute && slot.gain > 0.0f) titles.push_back(song->title);
        }
        job.load = [requests = makeRequests(), bpm = analysis::medianBpm(master->beats->beats)] {
            return loadSetup(requests, bpm);
        };
        job.name = exportName(titles, exportBars_) + " " + localTimestamp();
        return job;
    });
}

void DevPanel::drawExport(bool ready, const std::function<ExportJob()>& makeJob)
{
    const auto status = exporter_.status();
    if (status.state == Exporter::State::Running) {
        if (ImGui::Button("Cancel export")) exporter_.cancel();
        ImGui::SameLine();
        ImGui::ProgressBar(static_cast<float>(status.progress), ImVec2(260.0f * ImGui::GetStyle().FontScaleDpi, 0.0f));
        return;
    }
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Export")) {
        ExportJob job = makeJob();
        job.matched = mixMatched_;
        job.sampleRate = mixer_.sampleRate() > 0.0 ? mixer_.sampleRate() : 48000.0;
        job.bars = exportBars_;
        job.fadeBars = exportFade_ ? std::min(2, exportBars_) : 0;
        job.format = recordFormat_ == 1 ? AudioFormat::Flac : AudioFormat::Wav;
        job.folder = Recorder::defaultFolder();
        exporter_.start(std::move(job));
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Saves the mix as it is set up now, from its first bar, without playing it.\n"
                          "No count-in and no clicks. To save live moves (swaps, effects), use Record.\n"
                          "WAV or FLAC: the choice next to Record.");
    for (const int bars : {8, 16, 32, 64}) {
        ImGui::SameLine();
        ImGui::PushID(bars);
        if (ImGui::SmallButton(std::to_string(bars).c_str())) exportBars_ = bars;
        ImGui::PopID();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110.0f * ImGui::GetStyle().FontScaleDpi);
    if (ImGui::InputInt("bars##export", &exportBars_)) exportBars_ = std::clamp(exportBars_, 1, 999);
    ImGui::SameLine();
    ImGui::Checkbox("fade out##export", &exportFade_);
    ImGui::SetItemTooltip("Over the last 2 bars.");

    if (status.state == Exporter::State::Done)
        ImGui::TextDisabled("Exported %s (%s in %.1f s)", utf8(status.file.filename()).c_str(),
                            formatTime(status.seconds).c_str(), status.tookSeconds);
    else if (status.state == Exporter::State::Failed)
        ImGui::TextColored(kErrorColor, "Export failed: %s", status.error.c_str());
    else if (status.state == Exporter::State::Cancelled)
        ImGui::TextDisabled("Export cancelled");
}

void DevPanel::updateHoldKeys()
{
    static constexpr std::array<ImGuiKey, 3> kKeys = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3};
    const ImGuiIO& io = ImGui::GetIO();
    const bool typing = io.WantTextInput;
    for (int k = 0; k < 3; ++k)  // a new press takes over
        if (!typing && ImGui::IsKeyPressed(kKeys[static_cast<size_t>(k)], false)) holdKey_ = k + 1;
    if (holdKey_ > 0 && (typing || !ImGui::IsKeyDown(kKeys[static_cast<size_t>(holdKey_ - 1)]))) {
        holdKey_ = 0;  // released: fall back to another key still held
        for (int k = 0; k < 3 && !typing; ++k)
            if (ImGui::IsKeyDown(kKeys[static_cast<size_t>(k)])) holdKey_ = k + 1;
    }
    if (!mixer_.playing()) holdKey_ = 0;
    if (holdKey_ == 1) mixer_.setStutterBeats(io.KeyShift ? 0.25 : 0.125);
    mixer_.setHoldEffect(static_cast<dsp::HoldEffects::Effect>(holdKey_));
    mixer_.holdChanges(holdKey_ != 0);  // picks made during a hold land together after it
}

void DevPanel::releaseHold()
{
    holdKey_ = 0;
    mixer_.setHoldEffect(dsp::HoldEffects::Effect::None);
    mixer_.holdChanges(false);
}

void DevPanel::drawHoldEffects()
{
    if (!mixer_.playing()) return;
    static constexpr std::array<const char*, 3> kNames = {"1 stutter", "2 filter", "3 tape stop"};
    ImGui::TextDisabled("Hold:");
    for (int k = 0; k < 3; ++k) {
        ImGui::SameLine();
        if (holdKey_ == k + 1) ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.25f, 1.0f), "[%s]", kNames[static_cast<size_t>(k)]);
        else ImGui::TextDisabled(" %s ", kNames[static_cast<size_t>(k)]);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("Hold a key for an effect on the whole mix; let go and the music is back on the beat.\n"
                          "1 repeats the last 1/8 beat (with Shift: 1/4), 2 sweeps a low-pass down over 2 beats,\n"
                          "3 slows the mix to a stop over 1 beat.\n"
                          "Picks made while holding wait, then land together on the next bar.");
    if (const int waiting = mixer_.heldChanges(); waiting > 0) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "%d %s waiting", waiting, waiting == 1 ? "pick" : "picks");
    }
}

void DevPanel::updateSync()
{
    const BeatClock clock = mixer_.beatClock();
    const auto levels = mixer_.takeSlotLevels();  // the only reader
    const float dt = ImGui::GetIO().DeltaTime;
    for (size_t s = 0; s < levels.size(); ++s) slotMeters_[s] = std::max(levels[s], slotMeters_[s] * std::pow(0.05f, dt));

    deviceLatencyMs_ = audio_.deviceInfo().outputLatencyMs;
    const double latency = (deviceLatencyMs_ + syncCalibrationMs_) / 1000.0;
    syncBpm_ = clock.bpm();
    visualInput_.playing = clock.playing;
    visualInput_.beat = clock.heardBeat(AudioClock::nowNanos(), latency);
    visualInput_.beatsPerBar = clock.beatsPerBar;
    for (int s = 0; s < Mixer::kSlots; ++s) {
        const auto i = static_cast<size_t>(s);
        visualInput_.levels[i] = levels[i];
        visualInput_.used[i] = mixSlots_[i].used;
        visualInput_.colours[i] = roleColour(mixSlots_[i].role);
    }
}

void DevPanel::drawSync()
{
    if (!visualInput_.playing) return;
    const double beat = visualInput_.beat;
    const double whole = std::floor(beat);
    const double phase = beat - whole;  // 0 on the beat
    const auto bar = visualInput_.beatsPerBar > 0 ? visualInput_.beatsPerBar : 4;
    const bool beatOne = (static_cast<long long>(whole) % bar + bar) % bar == 0;

    // A square that flashes on every beat (brighter on Beat 1) and fades over the beat: watch
    // it against the clicks to set the calibration.
    const float flash = static_cast<float>(std::pow(1.0 - phase, 4.0));
    const float size = ImGui::GetFrameHeight() * 1.5f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec4 colour = beatOne ? ImVec4(1.0f, 0.45f, 0.2f, flash) : ImVec4(0.4f, 0.7f, 1.0f, flash * 0.8f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + size, at.y + size), ImGui::GetColorU32(colour), 4.0f);
    draw->AddRect(at, ImVec2(at.x + size, at.y + size), ImGui::GetColorU32(ImGuiCol_Border), 4.0f);
    ImGui::Dummy(ImVec2(size, size));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::Text("heard: beat %.2f  (%.1f BPM)", beat, syncBpm_);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
    ImGui::SliderFloat("sync calibration", &syncCalibrationMs_, -100.0f, 300.0f, "%+.0f ms");
    ImGui::SetItemTooltip("Added to the device's reported latency (%.1f ms). Raise it if the square flashes before\n"
                          "you hear the click (Bluetooth headphones need 150-250 ms). Ctrl+click to type.",
                          deviceLatencyMs_);
    ImGui::EndGroup();

    // Slot levels (after fader and mute, before the limiter): what the visuals will react to.
    const float width = ImGui::GetFontSize() * 2.2f;
    for (int s = 0; s < Mixer::kSlots; ++s) {
        if (!mixSlots_[static_cast<size_t>(s)].used) continue;
        const float db = 20.0f * std::log10(std::max(slotMeters_[static_cast<size_t>(s)], 1e-6f));
        char label[8];
        std::snprintf(label, sizeof(label), "%d", s + 1);
        ImGui::ProgressBar(std::clamp((db + 48.0f) / 48.0f, 0.0f, 1.0f), ImVec2(width, 0.0f), label);
        ImGui::SameLine();
    }
    ImGui::NewLine();
}

void DevPanel::drawRecorder()
{
    Recorder& recorder = mixer_.recorder();
    const auto status = recorder.status();
    const auto folder = Recorder::defaultFolder();

    if (status.recording) {
        if (ImGui::Button("Stop recording")) recorder.stop();
        ImGui::SameLine();
        const bool blink = std::fmod(ImGui::GetTime(), 1.0) < 0.6;
        ImGui::TextColored(blink ? kErrorColor : ImVec4(0.6f, 0.3f, 0.3f, 1.0f), "REC");
        ImGui::SameLine();
        ImGui::Text("%s%s", formatTime(status.seconds).c_str(),
                    status.seconds == 0.0 ? (mixer_.playing() ? " (starts at the first sound)" : " (press Play)") : "");
        if (status.droppedFrames > 0)
            ImGui::TextColored(kErrorColor, "%lld frames lost: the disk fell behind", static_cast<long long>(status.droppedFrames));
    } else {
        ImGui::BeginDisabled(!(mixer_.sampleRate() > 0.0));
        if (ImGui::Button("Record")) {
            Recorder::Options options;
            options.folder = folder;
            options.format = recordFormat_ == 1 ? Recorder::Format::Flac : Recorder::Format::Wav;
            options.stems = recordStems_;
            recorder.start(options, mixer_.sampleRate());
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Records what the mixer plays, with every swap, fader and mute, until you press Stop recording.\n"
                              "Clicks are left out, and so is the silence before the first sound.\n"
                              "Stopping the mixer pauses the recording.");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f * ImGui::GetStyle().FontScaleDpi);
        ImGui::Combo("##format", &recordFormat_, "WAV\0FLAC\0");
        ImGui::SetItemTooltip("WAV: 32-bit float, exact.\nFLAC: 24-bit, lossless, about half the size.");
        ImGui::SameLine();
        ImGui::Checkbox("stems##record", &recordStems_);
        ImGui::SetItemTooltip("Also one file per slot (32-bit float WAV), with its fader and mute moves,\n"
                              "before the limiter. Line them up at 0 in any audio editor.\n"
                              "Slots that stayed silent (empty, removed or muted) leave no file.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Open folder")) {
        std::error_code ignored;
        std::filesystem::create_directories(folder, ignored);
        SDL_OpenURL(utf8(folder).c_str());
    }
    ImGui::SetItemTooltip("%s", utf8(folder).c_str());

    if (!status.error.empty()) ImGui::TextColored(kErrorColor, "%s", status.error.c_str());
    if (!status.recording && !status.lastFiles.empty()) {
        ImGui::TextDisabled("Saved %s%s", utf8(status.lastFiles.front().filename()).c_str(),
                            status.lastFiles.size() > 1 ? " + stems" : "");
    }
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
