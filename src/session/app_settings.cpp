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
