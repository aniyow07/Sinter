#pragma once

// Hardware: draws the sampler's parts (faceplate, keys, little screen, name labels) and turns
// clicks on them into answers. Screens lay them out on a 1280 x 800 faceplate, which is scaled to
// the window and centred. UI thread only, between ImGui::NewFrame() and Render().

#include "ui/fonts.h"
#include "ui/theme.h"

#include "imgui.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace sinter::ui {

struct Box {  // in faceplate units
    float x, y, w, h;
};

class Hardware {
public:
    static constexpr float kWidth = 1280.0f, kHeight = 800.0f;
    // Every screen keeps to these edges, and starts its content below the header.
    static constexpr float kLeft = 52.0f, kRight = 1228.0f, kTop = 128.0f;
    enum class Icon { Play, Stop, Record, Undo, Redo, Help, Settings, Detach, Attach, Locked, Unlocked };  // Detach: out to a window of its own; Attach: back
    enum class Align { Left, Centre, Right };
    enum class Key { Plain, Main, Dark, Warn };  // Main: the lit colour

    Hardware(const Fonts& fonts, const Theme& theme, const FontSet& set, float textSize)
        : fonts_(fonts), theme_(theme), set_(set), textSize_(textSize) {}

    static constexpr Box kMessageLine{kLeft, 764.0f, 740.0f, 26.0f};
    // The drawing area: its size (scaled to fit the window) and where tips are written.
    struct Faceplate {
        float width = kWidth, height = kHeight;
        Box tipLine = kMessageLine;
    };
    // A window over the whole app with the faceplate. end() always follows begin().
    void begin(const char* id);  // the app's faceplate
    void begin(const char* id, const Faceplate& face);
    void end();

    const Theme& theme() const { return theme_; }
    Rgb litText() const;  // readable on the lit colour
    float scale() const { return scale_; }
    ImVec2 at(float x, float y) const { return {origin_.x + x * scale_, origin_.y + y * scale_}; }

    // Text shrinks to fit `box.w`, is centred in its height, and ends in "..." when far too long.
    void text(const Box& box, std::string_view text, TextKind kind, float size, Rgb colour, Align align = Align::Left);
    // The widest of the sizes up to `size` at which all these labels fit `width` without shrinking
    // on their own: for a row of keys that should look alike.
    float fit(std::span<const std::string_view> labels, TextKind kind, float size, float width) const;
    float textWidth(std::string_view text, TextKind kind, float size) const;  // what it takes unshrunk
    // What the mix plays now: on every page at the right of the little screen, and in the lights
    // under the logo. Set before the page is drawn.
    struct Playing {
        std::string tempo, key;  // empty: not shown
        int lights = 0;          // one for each beat of a bar
        int lit = -1;            // the beat heard now; -1: stopped
    };
    static constexpr int kMostLights = 4;  // room under the logo
    void show(Playing playing) { playing_ = std::move(playing); }
    // The logo, the lights and the little screen, the same on every page but the start.
    void header(std::string_view first, std::string_view second, float secondSize = 24.0f);
    static constexpr float kFacts = 116.0f;  // the width of the tempo and the key in it
    static constexpr Box kHeaderScreen{216.0f, 28.0f, 504.0f, 84.0f};  // from the line the pads start at
    static constexpr float kHeaderKey = 42.0f, kHeaderKeyHeight = 56.0f;  // the keys beside it
    // The settings key, in the top right corner of every page (NavBar draws it). A page's own keys end before it.
    static constexpr Box kSettingsKey{kRight - 48.0f, kHeaderKey, 48.0f, kHeaderKeyHeight};
    static constexpr float kHeaderKeysEnd = kSettingsKey.x - 16.0f;
    void logo(float x, float y, float size) { text({x, y, 420.0f, size}, "sinter", TextKind::Logo, size, theme_.text); }
    void screen(const Box& box, std::string_view first, std::string_view second);  // the little screen
    void panel(const Box& box);             // an empty little screen
    void well(const Box& box);              // the dark recess behind pads and rows
    void row(const Box& box);               // a raised strip in a well
    void nameLabel(const Box& box, std::string_view name, float size, float tilt = 0.0f, bool onRow = false);
    bool key(const char* id, const Box& box, std::string_view label, float size = 20.0f, Key kind = Key::Plain, bool live = true);  // not live: dim
    // A key's label shrinks to fit the key less this much (see fit()).
    static float keyMargin(float width) { return std::min(12.0f, width * 0.2f); }
    bool iconKey(const char* id, const Box& box, Icon icon, Key kind = Key::Plain, bool live = true);
    void tip(std::string_view text);  // when the mouse rests on the last key or pad: in the line at the bottom
    void message(std::string_view text);  // in the same line, while there is no tip
    void meter(const Box& box, float level);  // upright; level: peak, 1 = full scale
    void progress(const Box& box, float part);  // 0 to 1
    void progress(const Box& box, float part, Rgb colour);
    bool area(const char* id, const Box& box);  // an invisible button
    bool slider(const char* id, const Box& box, float& value, float low, float high);
    void strip(const Box& box, float part);  // a small lying fader, 0 to 1; only drawn
    bool fader(const char* id, const Box& box, float& value, float low, float high, bool live);  // upright; not live: dim; double-click: 1
    // A round knob, -1 to 1 with 0 straight up: drag up or right to turn it right. Near the
    // middle it snaps to 0; double-click: 0. A lamp under it lights when it is off the middle.
    bool knob(const char* id, const Box& box, float& value);
    enum class Pad { None, Off, Waiting, On, Muted, Hint };  // None: nothing to play here; Muted: on, not heard; Hint: a lit edge, fits well
    bool pad(const char* id, const Box& box, Pad state, bool chosen);
    // Upright bars, 0 to 1 high, around the middle of the box; the part already played is brighter.
    void wave(const Box& box, std::span<const float> heights, Rgb ink, float played);
    void led(const Box& box, bool on);
    void downArrow(float x, float y, Rgb c) { draw_->AddTriangleFilled(at(x - 7.0f, y - 4.0f), at(x + 7.0f, y - 4.0f), at(x, y + 5.0f), colour(c)); }
    void lamp(const Box& box, Rgb colour);  // a round light of any colour
    // A list over the screen, from the click that opens it until a click beside it.
    void openList(const char* id);
    bool beginList(const char* id, const Box& box);  // endList() only if true
    void endList();
    bool input(const char* id, const Box& box, char* buffer, size_t size, float textSize, bool focus,
               bool search = false);  // true on Enter; search: Esc empties it
    void swatch(const Box& box, const Theme& theme);  // a tiny faceplate

private:
    ImU32 colour(Rgb c, float alpha = 1.0f) const;
    void rect(const Box& box, Rgb c, float round);
    void bevel(const Box& box, const Bevel& b, float round);
    Rgb face(const Box& box, Key kind, bool live);  // draws the last area as a key; its ink
    enum class Ease : ImGuiID { Hover = 1, Down, Lit };
    float eased(Ease what, float target) const;  // of the last area: moves there in a few frames
    float pixels(TextKind kind, float size) const;

    const Fonts& fonts_;
    const Theme& theme_;
    const FontSet& set_;
    float textSize_;
    Playing playing_;
    float scale_ = 1.0f;
    Box tipLine_ = kMessageLine;
    std::string tip_, message_;  // one line for both, written in end(): whatever is drawn last, they never overlap
    ImDrawList* under_ = nullptr;  // the screen's, while a list is drawn
    float keyDown_ = 0.0f;  // how far the key drawn last is pressed
    ImVec2 origin_{0.0f, 0.0f};
    ImDrawList* draw_ = nullptr;
};

}  // namespace sinter::ui
