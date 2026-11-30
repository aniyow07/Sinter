#include "dsp/stretcher.h"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <signalsmith-stretch/signalsmith-stretch.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <cmath>

namespace sinter::dsp {

struct Stretcher::Impl {
    signalsmith::stretch::SignalsmithStretch<float> stretch{42};  // fixed seed: repeatable output
    int channels = 0;
};

Stretcher::Stretcher() : impl_(std::make_unique<Impl>()) {}
Stretcher::~Stretcher() = default;

void Stretcher::configure(int channels, double sampleRate)
{
    impl_->channels = channels;
    impl_->stretch.presetDefault(channels, static_cast<float>(sampleRate));
}

void Stretcher::reset() { impl_->stretch.reset(); }

void Stretcher::setTransposeSemitones(double semitones)
{
    impl_->stretch.setTransposeSemitones(static_cast<float>(semitones));
}

int Stretcher::inputLatency() const { return impl_->stretch.inputLatency(); }
int Stretcher::outputLatency() const { return impl_->stretch.outputLatency(); }

void Stretcher::process(const float* const* in, int inFrames, float* const* out, int outFrames)
{
    impl_->stretch.process(in, inFrames, out, outFrames);
}

void Stretcher::seek(const float* const* in, int inFrames, double playbackRate)
{
    impl_->stretch.seek(in, inFrames, playbackRate);
}

double rateChangeSemitones(double fromRate, double toRate) { return 12.0 * std::log2(fromRate / toRate); }

}  // namespace sinter::dsp
