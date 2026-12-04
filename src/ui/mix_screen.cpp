#include "ui/mix_screen.h"

#include "audio/audio_writer.h"

#include <algorithm>
#include <filesystem>
#include <string>

namespace sinter::ui {

namespace {

constexpr float kLeft = Hardware::kLeft, kWide = Hardware::kRight - Hardware::kLeft;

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

MixScreen::Action MixScreen::draw(Hardware& hw, const Context& c)
{
    const Theme& t = hw.theme();
    Action action = Action::None;
    hw.header("Mix", c.mixer.playing() ? "Playing" : "Stopped");
    if (hw.key("visuals", {900.0f, 42.0f, 180.0f, 56.0f}, "Visuals", 20.0f)) action = Action::Visuals;
    if (hw.backKey() || ImGui::IsKeyPressed(ImGuiKey_Escape))
        action = Action::Back;

    drawExport(hw, c);

    hw.text({kLeft, 312.0f, kWide, 34.0f}, "Effects: hold one, or several together with keys 1 to 6", TextKind::Plain, 24.0f, t.text);
    held_ = 0;
    if (c.effects.apart) {
        drawEffectsAway(hw, {kLeft, 356.0f, 300.0f, 160.0f}, c.effects);
    } else {
        held_ = drawEffectKeys(hw, {kLeft, 356.0f, kWide - 302.0f, 32.0f}, {kLeft, 400.0f, kWide - 260.0f, 174.0f}, 3, 20.0f, c.held, c.effects);
        drawDetachKey(hw, {kLeft + kWide - 294.0f, 356.0f, 34.0f, 32.0f}, c.effects);
        drawEffectControls(hw, {Hardware::kRight - 244.0f, 356.0f, 244.0f, 100.0f}, c.effects);
    }

    hw.text({kLeft, 606.0f, kWide, 34.0f}, "How it plays", TextKind::Plain, 24.0f, t.text);
    const float half = (kWide - 16.0f) * 0.5f;
    if (hw.key("matched", {kLeft, 650.0f, half, 70.0f}, c.mix.matched() ? "Same loudness: on" : "Same loudness: off", 22.0f,
               lit(c.mix.matched())))
        c.mix.setMatched(!c.mix.matched());
    const bool eight = c.mix.phraseBars() == 8;
    if (hw.key("phrase", {kLeft + half + 16.0f, 650.0f, half, 70.0f}, eight ? "New section: every 8 bars" : "New section: every 4 bars", 22.0f))
        c.mix.setPhraseBars(eight ? 4 : 8);

    return action;
}

void MixScreen::drawExport(Hardware& hw, const Context& c)
{
    const Theme& t = hw.theme();
    const auto status = c.exporter.status();
    const bool ready = c.mix.master() && c.mix.anySlotFilled();
    const bool running = status.state == Exporter::State::Running;
    hw.text({kLeft, 140.0f, 800.0f, 34.0f}, "Export the mix as it is set up now", TextKind::Plain, 24.0f, t.text);
    if (running) {
        if (hw.key("export", {kLeft, 184.0f, 364.0f, 70.0f}, "Cancel export", 22.0f)) c.exporter.cancel();
    } else if (hw.key("export", {kLeft, 184.0f, 364.0f, 70.0f}, "Export", 24.0f) && ready) {
        ExportJob job = c.mix.exportJob(bars_);
        job.name += " " + localTimestamp();
        job.sampleRate = c.mixer.sampleRate() > 0.0 ? c.mixer.sampleRate() : 48000.0;
        job.fadeBars = fade_ ? std::min(2, bars_) : 0;
        job.format = c.settings.recordFlac ? AudioFormat::Flac : AudioFormat::Wav;
        job.folder = Recorder::defaultFolder();
        c.exporter.start(std::move(job));
    }
    float x = kLeft + 380.0f;
    for (const int bars : {8, 16, 32, 64}) {
        ImGui::PushID(bars);
        if (hw.key("bars", {x, 184.0f, 140.0f, 70.0f}, std::to_string(bars) + " bars", 20.0f, lit(bars == bars_))) bars_ = bars;
        ImGui::PopID();
        x += 156.0f;
    }
    if (hw.key("fade", {x, 184.0f, Hardware::kRight - x, 70.0f}, "Fade out", 20.0f, lit(fade_))) fade_ = !fade_;
    std::string note = "Saved in your Music folder, under Sinter. No count-in, no clicks.";
    if (running) note = "Exporting " + std::to_string(static_cast<int>(status.progress * 100.0)) + "%";
    else if (status.state == Exporter::State::Failed) note = "Export failed: " + status.error;
    else if (!ready) note = "Turn on some pads first.";
    else if (status.state == Exporter::State::Done) note = "Saved " + utf8(status.file.filename());
    else if (status.state == Exporter::State::Cancelled) note = "Export cancelled";
    hw.text({kLeft, 264.0f, kWide, 30.0f}, note, TextKind::Plain, 19.0f, t.text);
}

}  // namespace sinter::ui
