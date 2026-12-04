#pragma once

// SceneChain: plays the kept scenes in order, a set number of bars each, once through or round
// and round. Plain logic on beats: MixSession asks it each frame what to go to and when.

#include <array>
#include <optional>
#include <span>

namespace sinter::session {

class SceneChain {
public:
    struct Step {
        int scene = -1;
        double beat = 0.0;  // heard from this master beat (a bar line)
    };
    static constexpr std::array<int, 4> kBarChoices{4, 8, 16, 32};

    bool on() const { return on_; }
    int bars() const { return bars_; }
    void setBars(int bars) { bars_ = bars > 0 ? bars : 8; }
    bool loop() const { return loop_; }
    void setLoop(bool loop) { loop_ = loop; }
    int current() const { return on_ ? current_ : -1; }

    // `kept[n]`: scene n has something in it. Starts at the first kept scene, heard from `beat`;
    // nullopt (and off) when there is none.
    std::optional<Step> start(std::span<const bool> kept, double beat, int beatsPerBar);
    void stop() { on_ = false; }

    // The change after the current scene; nullopt when off or at the end without loop.
    std::optional<Step> next(std::span<const bool> kept) const;

    // Once per frame with the beat being heard. Returns the next change once, `lead` beats before
    // it is heard, so its parts have time to load. Turns off after the last scene's bars without loop.
    std::optional<Step> due(std::span<const bool> kept, double beat, double lead);

private:
    bool on_ = false;
    bool loop_ = true;
    int bars_ = 8;
    int beatsPerBar_ = 4;
    int current_ = -1;
    double from_ = 0.0;  // the beat the current scene is heard from
    std::optional<Step> asked_;  // returned by due(), not heard yet
};

}  // namespace sinter::session
