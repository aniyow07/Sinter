#pragma once

// Notice: a short message ("Saved", "Undone") shown for a moment at the bottom of any screen.

#include <string>
#include <string_view>

namespace sinter::ui {

class Hardware;

class Notice {
public:
    void say(std::string text);
    void draw(Hardware& hw);  // last on the page

private:
    static constexpr double kSeconds = 2.5;
    std::string text_;
    double until_ = 0.0;
};

}  // namespace sinter::ui
