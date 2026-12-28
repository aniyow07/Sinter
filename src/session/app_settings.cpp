#include "session/app_settings.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace sinter::session {

std::string toJson(const AppSettings& s)
{
    auto* o = new juce::DynamicObject();  // owned by the var
    const juce::var owner(o);
    o->setProperty("theme", juce::String(s.theme));
    o->setProperty("fonts", juce::String(s.fonts));
    o->setProperty("textSize", static_cast<double>(s.textSize));
    o->setProperty("guitarAndPiano", s.guitarAndPiano);
    o->setProperty("recordFlac", s.recordFlac);
    o->setProperty("recordParts", s.recordParts);
    o->setProperty("soundDelayMs", static_cast<double>(s.soundDelayMs));
    o->setProperty("windowWidth", s.windowWidth);
    o->setProperty("windowHeight", s.windowHeight);
    o->setProperty("maximized", s.maximized);
    if (s.effectToggles) {
        juce::Array<juce::var> ids;
        for (const std::string& id : *s.effectToggles) ids.add(juce::String(id));
        o->setProperty("effectToggles", ids);
    }
    o->setProperty("effectsApart", s.effectsApart);
    o->setProperty("scenesAfterVocal", s.scenesAfterVocal);
    o->setProperty("vocalBlendBeats", s.vocalBlendBeats);
    o->setProperty("effectsX", s.effectsX);
    o->setProperty("effectsY", s.effectsY);
    o->setProperty("effectsWidth", s.effectsWidth);
    o->setProperty("effectsHeight", s.effectsHeight);
    if (!s.effectTabs.empty()) {
        juce::Array<juce::var> tabs;
        for (const auto& tab : s.effectTabs) {
            juce::Array<juce::var> ids;
            for (const std::string& id : tab) ids.add(juce::String(id));
            tabs.add(ids);
        }
        o->setProperty("effectTabs", tabs);
    }
    return juce::JSON::toString(owner, juce::JSON::FormatOptions().withMaxDecimalPlaces(9)).toStdString();
}

AppSettings settingsFromJson(std::string_view text)
{
    AppSettings s;
    if (!juce::CharPointer_UTF8::isValidString(text.data(), static_cast<int>(text.size()))) return s;
    juce::var root;
    if (juce::JSON::parse(juce::String::fromUTF8(text.data(), static_cast<int>(text.size())), root).failed()) return s;
    if (const juce::var v = root["theme"]; v.isString()) s.theme = v.toString().toStdString();
    if (const juce::var v = root["fonts"]; v.isString()) s.fonts = v.toString().toStdString();
    if (const juce::var v = root["guitarAndPiano"]; v.isBool()) s.guitarAndPiano = static_cast<bool>(v);
    if (const juce::var v = root["recordFlac"]; v.isBool()) s.recordFlac = static_cast<bool>(v);
    if (const juce::var v = root["recordParts"]; v.isBool()) s.recordParts = static_cast<bool>(v);
    if (const juce::var v = root["textSize"]; v.isDouble() || v.isInt()) {
        const auto size = static_cast<float>(static_cast<double>(v));
        if (std::isfinite(size)) s.textSize = std::clamp(size, kSmallestText, kLargestText);
    }
    if (const juce::var v = root["soundDelayMs"]; v.isDouble() || v.isInt()) {
        const auto delay = static_cast<float>(static_cast<double>(v));
        if (std::isfinite(delay)) s.soundDelayMs = std::clamp(delay, kShortestDelayMs, kLongestDelayMs);
    }
    const juce::var w = root["windowWidth"], h = root["windowHeight"];
    if (w.isInt() && h.isInt() && static_cast<int>(w) >= kSmallestWindow && static_cast<int>(h) >= kSmallestWindow) {
        s.windowWidth = static_cast<int>(w);
        s.windowHeight = static_cast<int>(h);
    }
    if (const juce::var v = root["maximized"]; v.isBool()) s.maximized = static_cast<bool>(v);
    if (const juce::var v = root["effectToggles"]; v.isArray()) {
        auto& ids = s.effectToggles.emplace();
        for (const juce::var& id : *v.getArray())
            if (id.isString()) ids.push_back(id.toString().toStdString());
    }
    if (const juce::var v = root["effectsApart"]; v.isBool()) s.effectsApart = static_cast<bool>(v);
    if (const juce::var v = root["scenesAfterVocal"]; v.isBool()) s.scenesAfterVocal = static_cast<bool>(v);
    if (const juce::var v = root["vocalBlendBeats"]; v.isDouble() || v.isInt()) {
        const auto beats = static_cast<double>(v);
        if (std::isfinite(beats)) s.vocalBlendBeats = std::clamp(beats, 0.0, kLongestBlendBeats);
    }
    const juce::var ex = root["effectsX"], ey = root["effectsY"], ew = root["effectsWidth"], eh = root["effectsHeight"];
    if (ex.isInt() && ey.isInt() && ew.isInt() && eh.isInt() && static_cast<int>(ew) >= kSmallestWindow && static_cast<int>(eh) >= kSmallestWindow / 2) {
        s.effectsX = static_cast<int>(ex);
        s.effectsY = static_cast<int>(ey);
        s.effectsWidth = static_cast<int>(ew);
        s.effectsHeight = static_cast<int>(eh);
    }
    if (const juce::var v = root["effectTabs"]; v.isArray())  // which ids are known: ui::EffectTabs::fromIds
        for (const juce::var& tab : *v.getArray()) {
            auto& ids = s.effectTabs.emplace_back();
            if (tab.isArray())
                for (const juce::var& id : *tab.getArray())
                    if (id.isString()) ids.push_back(id.toString().toStdString());
        }
    return s;
}

AppSettings loadSettings(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    return settingsFromJson(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
}

bool saveSettings(const std::filesystem::path& file, const AppSettings& settings)
{
    // Written beside the file first, then put in its place in one step.
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    auto part = file;
    part += ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << toJson(settings);
        out.close();
        if (!out) return false;
    }
    std::filesystem::rename(part, file, ec);
    return !ec;
}

}  // namespace sinter::session
