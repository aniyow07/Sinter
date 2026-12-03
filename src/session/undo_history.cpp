#include "session/undo_history.h"

#include <utility>

namespace sinter::session {

void UndoHistory::restart(MixState now)
{
    now_ = std::move(now);
    undo_.clear();
    redo_.clear();
}

void UndoHistory::observe(const MixState& now)
{
    if (now_ && *now_ == now) return;
    if (now_) {
        undo_.push_back(std::move(*now_));
        if (undo_.size() > kMost) undo_.pop_front();
        redo_.clear();
    }
    now_ = now;
}

void UndoHistory::undone(MixState now)
{
    undo_.pop_back();
    redo_.push_back(std::move(*now_));
    now_ = std::move(now);
}

void UndoHistory::redone(MixState now)
{
    redo_.pop_back();
    undo_.push_back(std::move(*now_));
    now_ = std::move(now);
}

}  // namespace sinter::session
