#include "session/scene_chain.h"

namespace sinter::session {

namespace {

int nextKept(std::span<const bool> kept, int after, bool loop)
{
    const int count = static_cast<int>(kept.size());
    for (int i = after + 1; i < count; ++i)
        if (kept[static_cast<size_t>(i)]) return i;
    if (!loop) return -1;
    for (int i = 0; i <= after && i < count; ++i)
        if (kept[static_cast<size_t>(i)]) return i;
    return -1;
}

}  // namespace

std::optional<SceneChain::Step> SceneChain::start(std::span<const bool> kept, double beat, int beatsPerBar)
{
    const int first = nextKept(kept, -1, false);
    on_ = first >= 0;
    if (!on_) return std::nullopt;
    beatsPerBar_ = beatsPerBar > 0 ? beatsPerBar : 4;
    current_ = first;
    from_ = beat;
    asked_.reset();
    return Step{first, beat};
}

std::optional<SceneChain::Step> SceneChain::next(std::span<const bool> kept) const
{
    if (!on_) return std::nullopt;
    if (asked_) return asked_;
    const int scene = nextKept(kept, current_, loop_);
    if (scene < 0) return std::nullopt;
    return Step{scene, from_ + static_cast<double>(bars_ * beatsPerBar_)};
}

std::optional<SceneChain::Step> SceneChain::due(std::span<const bool> kept, double beat, double lead)
{
    if (!on_) return std::nullopt;
    if (asked_ && beat >= asked_->beat) {  // it is heard now: the next one counts from here
        current_ = asked_->scene;
        from_ = asked_->beat;
        asked_.reset();
    }
    const auto step = next(kept);
    if (!step) {
        if (beat >= from_ + static_cast<double>(bars_ * beatsPerBar_)) on_ = false;  // the last one played out
        return std::nullopt;
    }
    if (asked_ || beat < step->beat - lead) return std::nullopt;
    asked_ = step;
    return step;
}

}  // namespace sinter::session
