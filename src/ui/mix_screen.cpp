#include "ui/mix_screen.h"

#include "audio/audio_writer.h"
#include "ui/layout.h"

#include <algorithm>
#include <filesystem>
#include <string>

namespace sinter::ui {

namespace {

using namespace layout;

constexpr float kLeft = Hardware::kLeft, kWide = Hardware::kRight - Hardware::kLeft;
// Three groups down the page, each a title and its keys, as far apart as fits.
constexpr float kKeys = 64.0f, kTitleGap = kContent - kTitle, kNoteHeight = 24.0f;
constexpr float kNoteY = kContent + kKeys + kNearRow;
constexpr float kPlaysY = kContentEnd - kKeyEdge - kKeys;
constexpr float kTabs = 32.0f, kEffects = 176.0f;
constexpr float kGroups = (kPlaysY - kTitleGap - (kNoteY + kNoteHeight) - (kTitleGap + kTabs + kNearRow + kEffects + kKeyEdge)) * 0.5f;
constexpr float kTabsY = kNoteY + kNoteHeight + kGroups + kTitleGap;

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

Hardware::Key lit(bool on)
{
    return on ? Hardware::Key::Main : Hardware::Key::Plain;
}

}  // namespace

void MixScreen::draw(Hardware& hw, const Context& c)
{
    const Theme& t = hw.theme();
    hw.header("Mix", c.mixer.playing() ? "Playing" : "Stopped");
    drawExport(hw, c);

    hw.text({kLeft, kTabsY - kTitleGap, kWide, kTitleHeight}, "Effects: hold one, or several together with keys 1 to 6", TextKind::Plain, 24.0f, t.text);
    held_ = 0;
    if (c.effects.apart) {
        drawEffectsAway(hw, {kLeft, kTabsY, 300.0f, 160.0f}, c.effects);
    } else {
        constexpr float kSettings = 244.0f, kFamily = kWide - kSettings - kApart, kDetach = 34.0f;
        held_ = drawEffectKeys(hw, {kLeft, kTabsY, kFamily - kDetach - kNear, kTabs}, {kLeft, kTabsY + kTabs + kNearRow, kFamily, kEffects}, 3, 20.0f, c.held,
                               c.effects);
        drawDetachKey(hw, {kLeft + kFamily - kDetach, kTabsY, kDetach, kTabs}, c.effects);
        drawEffectControls(hw, {Hardware::kRight - kSettings, kTabsY, kSettings, 100.0f}, c.effects);
    }

    hw.text({kLeft, kPlaysY - kTitleGap, kWide, kTitleHeight}, "How it plays", TextKind::Plain, 24.0f, t.text);
    const float half = (kWide - kNear) * 0.5f;
    if (hw.key("matched", {kLeft, kPlaysY, half, kKeys}, c.mix.matched() ? "Same loudness: on" : "Same loudness: off", 22.0f,
               lit(c.mix.matched())))
        c.mix.setMatched(!c.mix.matched());
    const bool eight = c.mix.phraseBars() == 8;
    if (hw.key("phrase", {kLeft + half + kNear, kPlaysY, half, kKeys}, eight ? "New section: every 8 bars" : "New section: every 4 bars", 22.0f))
        c.mix.setPhraseBars(eight ? 4 : 8);
}

void MixScreen::drawExport(Hardware& hw, const Context& c)
{
    const Theme& t = hw.theme();
    const auto status = c.exporter.status();
    const bool ready = c.mix.master() && c.mix.anySlotFilled();
    const bool running = status.state == Exporter::State::Running;
    hw.text({kLeft, kTitle, 800.0f, kTitleHeight}, "Export the mix as it is set up now", TextKind::Plain, 24.0f, t.text);
    constexpr float kExport = 364.0f, kBars = 140.0f;
    if (running) {
        if (hw.key("export", {kLeft, kContent, kExport, kKeys}, "Cancel export", 22.0f)) c.exporter.cancel();
    } else if (hw.key("export", {kLeft, kContent, kExport, kKeys}, "Export", 24.0f) && ready) {
        ExportJob job = c.mix.exportJob(bars_);
        job.name += " " + localTimestamp();
        job.sampleRate = c.mixer.sampleRate() > 0.0 ? c.mixer.sampleRate() : 48000.0;
        job.fadeBars = fade_ ? std::min(2, bars_) : 0;
        job.format = c.settings.recordFlac ? AudioFormat::Flac : AudioFormat::Wav;
        job.folder = Recorder::defaultFolder();
        c.exporter.start(std::move(job));
    }
    float x = kLeft + kExport + kApart;
    for (const int bars : {8, 16, 32, 64}) {
        ImGui::PushID(bars);
        if (hw.key("bars", {x, kContent, kBars, kKeys}, std::to_string(bars) + " bars", 20.0f, lit(bars == bars_))) bars_ = bars;
        ImGui::PopID();
        x += kBars + kNear;
    }
    x += kApart - kNear;
    if (hw.key("fade", {x, kContent, Hardware::kRight - x, kKeys}, "Fade out", 20.0f, lit(fade_))) fade_ = !fade_;
    std::string note = "Saved in your Music folder, under Sinter. No count-in, no clicks.";
    if (running) note = "Exporting " + std::to_string(static_cast<int>(status.progress * 100.0)) + "%";
    else if (status.state == Exporter::State::Failed) note = "Export failed: " + status.error;
    else if (!ready) note = "Turn on some pads first.";
    else if (status.state == Exporter::State::Done) note = "Saved " + utf8(status.file.filename());
    else if (status.state == Exporter::State::Cancelled) note = "Export cancelled";
    hw.text({kLeft, kNoteY, kWide, kNoteHeight}, note, TextKind::Plain, 19.0f, t.text);
}

}  // namespace sinter::ui
