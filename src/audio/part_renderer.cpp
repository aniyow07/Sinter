#include "audio/part_renderer.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace sinter {

PartSource::SectionLoop sectionLoop(const dsp::BeatWarp& warp, double startSeconds, double endSeconds, int beatsPerBar)
{
    const double bar = static_cast<double>(beatsPerBar);
    PartSource::SectionLoop loop;
    loop.start = std::round(warp.masterBeat(startSeconds) / bar) * bar;
    loop.end = std::max(loop.start + bar, std::round(warp.masterBeat(endSeconds) / bar) * bar);
    return loop;
}

PartRenderer::PartRenderer(PartSource source, double outputRate, int maxFrames)
    : PartRenderer(std::make_shared<const PartSource>(std::move(source)), outputRate, maxFrames)
{
}

PartRenderer::PartRenderer(std::shared_ptr<const PartSource> source, double outputRate, int maxFrames)
    : source_(std::move(source)), outputRate_(outputRate), maxFrames_(maxFrames)
{
    if (!source_) throw std::invalid_argument("PartRenderer: no source");
    if (source_->channels.empty() || source_->channels.size() > 2) throw std::invalid_argument("PartRenderer: 1 or 2 channels");
    stretcher_.configure(2, source_->sampleRate);
    stretcher_.setTransposeSemitones(source_->transposeSemitones + dsp::rateChangeSemitones(source_->sampleRate, outputRate_));
    // Input per block: up to maxFrames output frames at a stretch of up to 4x, plus a seek.
    const size_t inputCapacity = static_cast<size_t>(std::max(maxFrames_ * 8, stretcher_.inputLatency() * 4 + 65536));
    input_.assign(2, std::vector<float>(inputCapacity));
    output_.assign(2, std::vector<float>(static_cast<size_t>(maxFrames_)));
}

double PartRenderer::inputPosition(double masterBeat) const
{
    return source_->warp.sourceTime(masterBeat + offset_) * source_->sampleRate + stretcher_.inputLatency();
}

void PartRenderer::readInput(int64_t from, int frames)
{
    const auto length = static_cast<int64_t>(source_->channels[0].size());
    for (int c = 0; c < 2; ++c) {
        const auto& src = source_->channels[std::min<size_t>(static_cast<size_t>(c), source_->channels.size() - 1)];
        float* dst = input_[static_cast<size_t>(c)].data();
        for (int i = 0; i < frames; ++i) {
            const int64_t at = from + i;
            dst[i] = at >= 0 && at < length ? src[static_cast<size_t>(at)] * source_->gain : 0.0f;
        }
    }
}

void PartRenderer::start(double masterBeat, double beatsPerFrame, double partOffset)
{
    startBeat_ = masterBeat;
    offset_ = partOffset;
    beatsPerFrame_ = beatsPerFrame;
    rendered_ = 0;
    stretcher_.reset();
    // The output the stretcher returns now belongs to input fed outputLatency frames earlier:
    // input is fed for the beat outputLatency frames ahead of the output.
    const double aheadBeat = masterBeat + stretcher_.outputLatency() * beatsPerFrame_;
    inputCursor_ = static_cast<int64_t>(std::llround(inputPosition(aheadBeat)));
    // Prime with the audio just before that point.
    const int seekFrames = std::min(static_cast<int>(input_[0].size()), stretcher_.inputLatency() * 2 + 4096);
    readInput(inputCursor_ - seekFrames, seekFrames);
    const float* in[] = {input_[0].data(), input_[1].data()};
    const double rate = (inputPosition(aheadBeat + beatsPerFrame_ * 1000) - inputPosition(aheadBeat)) / 1000.0;
    stretcher_.seek(in, seekFrames, rate);
}

void PartRenderer::render(float* const* out, int frames)
{
    if (frames > maxFrames_) throw std::invalid_argument("PartRenderer: block too large");
    const double aheadBeat =
        startBeat_ + static_cast<double>(rendered_ + frames + stretcher_.outputLatency()) * beatsPerFrame_;
    const auto inputEnd = static_cast<int64_t>(std::llround(inputPosition(aheadBeat)));
    const int inputFrames = static_cast<int>(std::clamp<int64_t>(inputEnd - inputCursor_, 0, static_cast<int64_t>(input_[0].size())));
    readInput(inputCursor_, inputFrames);
    inputCursor_ += inputFrames;
    const float* in[] = {input_[0].data(), input_[1].data()};
    stretcher_.process(in, inputFrames, out, frames);
    rendered_ += frames;
}

double PartRenderer::masterBeat() const { return startBeat_ + static_cast<double>(rendered_) * beatsPerFrame_; }

}  // namespace sinter
