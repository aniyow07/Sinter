#pragma once

// Hardware: draws the sampler's parts (faceplate, keys, little screen, name labels) and turns
// clicks on them into answers. Screens lay them out on a 1280 x 800 faceplate, which is scaled to
// the window and centred. UI thread only, between ImGui::NewFrame() and Render().

#include "ui/fonts.h"
#include "ui/theme.h"

#include "imgui.h"

#include <string>
#include <string_view>

namespace sinter::ui {

struct Box {  // in faceplate units
    float x, y, w, h;
};

class Hardware {
public:
    static constexpr float kWidth = 1280.0f, kHeight = 800.0f;
    enum class Align { Left, Centre, Right };
    enum class Key { Plain, Main, Dark, Warn };  // Main: the lit colour

    Hardware(const Fonts& fonts, const Theme& theme, const FontSet& set, float textSize)
        : fonts_(fonts), theme_(theme), set_(set), textSize_(textSize) {}

    // A window over the whole app with the faceplate. end() always follows begin().
    void begin(const char* id);
    void end();

    const Theme& theme() const { return theme_; }
    Rgb litText() const;  // readable on the lit colour
    float scale() const { return scale_; }
    ImVec2 at(float x, float y) const { return {origin_.x + x * scale_, origin_.y + y * scale_}; }

    // Text shrinks to fit `box.w`, is centred in its height, and ends in "..." when far too long.
    void text(const Box& box, std::string_view text, TextKind kind, float size, Rgb colour, Align align = Align::Left);
    void logo(float x, float y, float size) { text({x, y, 420.0f, size}, "sinter", TextKind::Logo, size, theme_.text); }
    void screen(const Box& box, std::string_view first, std::string_view second);  // the little screen
    void well(const Box& box);              // the dark recess behind pads and rows
    void row(const Box& box);               // a raised strip in a well
    void nameLabel(const Box& box, std::string_view name, float size, float tilt = 0.0f, bool onRow = false);
    bool key(const char* id, const Box& box, std::string_view label, float size = 20.0f, Key kind = Key::Plain);
    bool area(const char* id, const Box& box);  // an invisible button
    bool slider(const char* id, const Box& box, float& value, float low, float high);
    bool fader(const char* id, const Box& box, float& value, float low, float high, bool live);  // upright; not live: dim; double-click: 1
    enum class Pad { None, Off, Waiting, On, Hint };  // None: nothing to play here; Hint: a lit edge, fits well
    bool pad(const char* id, const Box& box, Pad state, bool chosen);
    void led(const Box& box, bool on);
    bool input(const char* id, const Box& box, char* buffer, size_t size, float textSize, bool focus,
               bool search = false);  // true on Enter; search: Esc empties it
    void swatch(const Box& box, const Theme& theme);  // a tiny faceplate

private:
    ImU32 colour(Rgb c, float alpha = 1.0f) const;
    void rect(const Box& box, Rgb c, float round);
    void bevel(const Box& box, const Bevel& b, float round);

    const Fonts& fonts_;
    const Theme& theme_;
    const FontSet& set_;
    float textSize_;
    float scale_ = 1.0f;
    ImVec2 origin_{0.0f, 0.0f};
    ImDrawList* draw_ = nullptr;
};

}  // namespace sinter::ui
