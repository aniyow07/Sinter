#pragma once

// UndoHistory: the states a mix was in. Told the current state every frame, it keeps the one
// before each change. Plain data: putting a state back is up to the mix.

#include "audio/mixer.h"
#include "project/project.h"

#include <array>
#include <deque>
#include <optional>
#include <vector>

namespace sinter::session {

// What undo brings back.
struct MixState {
    std::array<std::optional<project::Slot>, Mixer::kSlots> slots;  // by mixer slot; nullopt: not used
    project::SongRef master;
    std::vector<project::SongRef> songs;
    std::array<project::Scene, project::kScenes> scenes;
    std::vector<project::Sharing> sharing;
    bool operator==(const MixState&) const = default;
};

class UndoHistory {
public:
    static constexpr std::size_t kMost = 100;

    void restart(MixState now);  // forgets everything
    void observe(const MixState& now);
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    const MixState& undoTo() const { return undo_.back(); }
    const MixState& redoTo() const { return redo_.back(); }
    // After undoTo() / redoTo() was put back; `now` is what came of it.
    void undone(MixState now);
    void redone(MixState now);

private:
    std::optional<MixState> now_;
    std::deque<MixState> undo_, redo_;
};

}  // namespace sinter::session
