#include "project/project.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace sinter::project {

namespace {

constexpr int kMaxSlots = 64;  // far above any mixer: only guards against a damaged file

juce::String toJuce(const std::string& s)
{
    return juce::String::fromUTF8(s.data(), static_cast<int>(s.size()));
}

std::string text(const juce::var& object, const char* key)
{
    const juce::var v = object[key];
    return v.isString() ? v.toString().toStdString() : std::string();
}

bool flag(const juce::var& object, const char* key, bool fallback)
{
    const juce::var v = object[key];
    return v.isBool() ? static_cast<bool>(v) : fallback;
}

std::optional<double> number(const juce::var& object, const char* key)
{
    const juce::var v = object[key];
    if (!v.isInt() && !v.isInt64() && !v.isDouble()) return std::nullopt;
    const double d = v;
    return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
}

juce::var songToVar(const SongRef& song)
{
    auto* o = new juce::DynamicObject();  // owned by the var
    o->setProperty("hash", toJuce(song.hash));
    o->setProperty("title", toJuce(song.title));
    return juce::var(o);
}

SongRef songFromVar(const juce::var& v)
{
    return {text(v, "hash"), text(v, "title")};
}

juce::var slotsToVar(const std::vector<Slot>& list)
{
    juce::Array<juce::var> slots;
    for (const auto& slot : list) {
        auto* o = new juce::DynamicObject();
        slots.add(juce::var(o));
        o->setProperty("role", toJuce(slot.role));
        o->setProperty("song", songToVar(slot.song));
        o->setProperty("stem", toJuce(slot.stem));
        if (slot.section) {
            auto* s = new juce::DynamicObject();
            o->setProperty("section", juce::var(s));
            s->setProperty("label", toJuce(slot.section->label));
            s->setProperty("start", slot.section->start);
        }
        o->setProperty("gain", static_cast<double>(slot.gain));
        o->setProperty("mute", slot.mute);
    }
    return slots;
}

Slot slotFromVar(const juce::var& v)
{
    Slot slot;
    slot.role = text(v, "role");
    slot.song = songFromVar(v["song"]);
    slot.stem = text(v, "stem");
    if (const juce::var s = v["section"]; s.getDynamicObject() != nullptr)
        slot.section = SectionRef{text(s, "label"), number(s, "start").value_or(0.0)};
    slot.gain = static_cast<float>(std::clamp(number(v, "gain").value_or(1.0), 0.0, static_cast<double>(kMaxGain)));
    slot.mute = flag(v, "mute", false);
    return slot;
}

}  // namespace

std::string toJson(const Project& project)
{
    auto* root = new juce::DynamicObject();
    const juce::var owner(root);
    root->setProperty("sinterProject", kFormatVersion);
    root->setProperty("name", toJuce(project.name));
    root->setProperty("master", songToVar(project.master));
    juce::Array<juce::var> songs;
    for (const auto& song : project.songs) songs.add(songToVar(song));
    root->setProperty("songs", songs);
    root->setProperty("clicks", project.clicks);
    root->setProperty("matched", project.matched);
    root->setProperty("phraseBars", project.phraseBars);
    root->setProperty("ducking", project.ducking);
    root->setProperty("slots", slotsToVar(project.slots));
    juce::Array<juce::var> scenes;
    for (const auto& scene : project.scenes) scenes.add(slotsToVar(scene.slots));
    root->setProperty("scenes", scenes);
    juce::Array<juce::var> sharing;
    for (const auto& x : project.sharing) {
        auto* o = new juce::DynamicObject();
        sharing.add(juce::var(o));
        o->setProperty("stem", toJuce(x.stem));
        o->setProperty("split", x.split);
        o->setProperty("turnBars", x.turnBars);
    }
    root->setProperty("sharing", sharing);
    const auto format = juce::JSON::FormatOptions().withMaxDecimalPlaces(17);
    return juce::JSON::toString(owner, format).toStdString();
}

std::optional<Project> fromJson(std::string_view json, std::string& error)
{
    const auto fail = [&](const char* message) -> std::optional<Project> {
        error = message;
        return std::nullopt;
    };
    if (!juce::CharPointer_UTF8::isValidString(json.data(), static_cast<int>(json.size())))
        return fail("This project file is damaged.");
    juce::var root;
    const auto parsed = juce::JSON::parse(juce::String::fromUTF8(json.data(), static_cast<int>(json.size())), root);
    if (parsed.failed() || root.getDynamicObject() == nullptr) return fail("This project file is damaged.");
    const auto version = number(root, "sinterProject");
    if (!version || *version < 1.0) return fail("This is not a Sinter project file.");
    if (*version > kFormatVersion) return fail("This project was made by a newer version of Sinter.");
    const auto* slots = root["slots"].getArray();
    if (slots == nullptr || slots->size() > kMaxSlots) return fail("This project file is damaged.");

    Project p;
    p.name = text(root, "name");
    p.master = songFromVar(root["master"]);
    if (const auto* songs = root["songs"].getArray())
        for (const auto& v : *songs) {
            SongRef song = songFromVar(v);
            const bool twice = std::any_of(p.songs.begin(), p.songs.end(), [&](const SongRef& s) { return s.hash == song.hash; });
            if (!song.hash.empty() && !twice) p.songs.push_back(std::move(song));
        }
    p.clicks = flag(root, "clicks", true);
    p.matched = flag(root, "matched", true);
    p.ducking = flag(root, "ducking", false);
    p.phraseBars = number(root, "phraseBars").value_or(4.0) == 8.0 ? 8 : 4;
    for (const auto& v : *slots) {
        if (v.getDynamicObject() == nullptr) return fail("This project file is damaged.");
        p.slots.push_back(slotFromVar(v));
    }
    if (const auto* scenes = root["scenes"].getArray())  // not in older files
        for (int i = 0; i < kScenes && i < scenes->size(); ++i)
            if (const auto* parts = (*scenes)[i].getArray())
                for (const auto& v : *parts) {
                    auto& into = p.scenes[static_cast<size_t>(i)].slots;
                    if (v.getDynamicObject() != nullptr && into.size() < kMaxSlots) into.push_back(slotFromVar(v));
                }
    if (const auto* sharing = root["sharing"].getArray())
        for (const auto& v : *sharing) {
            const Sharing x{text(v, "stem"), flag(v, "split", false), static_cast<int>(std::clamp(number(v, "turnBars").value_or(0.0), 0.0, 8.0))};
            const bool twice = std::any_of(p.sharing.begin(), p.sharing.end(), [&](const Sharing& s) { return s.stem == x.stem; });
            if (!x.stem.empty() && !twice && (x.split || x.turnBars > 0)) p.sharing.push_back(x);
        }
    return p;
}

}  // namespace sinter::project
