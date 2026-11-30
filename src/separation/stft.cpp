#include "separation/stft.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace sinter::separation {

void reflectPad(std::span<const float> x, int left, int right, std::vector<float>& out)
{
    const auto n = static_cast<int64_t>(x.size());
    if (left >= n || right >= n) throw std::invalid_argument("reflectPad: input too short");
    out.resize(static_cast<size_t>(n + left + right));
    for (int i = 0; i < left; ++i) out[static_cast<size_t>(i)] = x[static_cast<size_t>(left - i)];
    std::copy(x.begin(), x.end(), out.begin() + left);
    for (int i = 0; i < right; ++i) out[static_cast<size_t>(left + n + i)] = x[static_cast<size_t>(n - 2 - i)];
}

struct Stft::Fft {
    explicit Fft(int order) : fft(order) {}
    juce::dsp::FFT fft;
};

namespace {
int fftOrder(int nfft)
{
    int order = 0;
    while ((1 << order) < nfft) ++order;
    if ((1 << order) != nfft) throw std::invalid_argument("Stft: nfft must be a power of two");
    return order;
}
}  // namespace

Stft::Stft(int nfft, int hop, bool normalized)
    : nfft_(nfft), hop_(hop), normalized_(normalized), fft_(std::make_unique<Fft>(fftOrder(nfft))),
      window_(static_cast<size_t>(nfft)), buffer_(2 * static_cast<size_t>(nfft))
{
    // Periodic Hann, like torch.hann_window(nfft).
    for (int i = 0; i < nfft; ++i)
        window_[static_cast<size_t>(i)] =
            static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / nfft));
}

Stft::~Stft() = default;

void Stft::forward(std::span<const float> x, std::span<Complex> out)
{
    const int frameCount = frames(static_cast<int64_t>(x.size()));
    const int binCount = bins();
    if (out.size() != static_cast<size_t>(binCount) * static_cast<size_t>(frameCount))
        throw std::invalid_argument("Stft::forward: wrong output size");

    reflectPad(x, nfft_ / 2, nfft_ / 2, padded_);
    const float scale = normalized_ ? 1.0f / std::sqrt(static_cast<float>(nfft_)) : 1.0f;
    for (int f = 0; f < frameCount; ++f) {
        const float* src = padded_.data() + static_cast<size_t>(f) * hop_;
        for (int i = 0; i < nfft_; ++i) buffer_[static_cast<size_t>(i)] = src[i] * window_[static_cast<size_t>(i)];
        std::fill(buffer_.begin() + nfft_, buffer_.end(), 0.0f);
        fft_->fft.performRealOnlyForwardTransform(buffer_.data(), true);
        for (int b = 0; b < binCount; ++b)
            out[static_cast<size_t>(b) * frameCount + f] =
                Complex(buffer_[2 * static_cast<size_t>(b)], buffer_[2 * static_cast<size_t>(b) + 1]) * scale;
    }
}

void Stft::inverse(std::span<const Complex> z, int frameCount, std::span<float> out)
{
    const int binCount = bins();
    if (z.size() != static_cast<size_t>(binCount) * static_cast<size_t>(frameCount))
        throw std::invalid_argument("Stft::inverse: wrong spectrogram size");

    const size_t total = static_cast<size_t>(nfft_) + static_cast<size_t>(hop_) * (frameCount - 1);
    sum_.assign(total, 0.0);
    envelope_.assign(total, 0.0);
    // JUCE's inverse already divides by nfft (like irfft); "normalized" multiplies by sqrt(nfft).
    const float scale = normalized_ ? std::sqrt(static_cast<float>(nfft_)) : 1.0f;
    for (int f = 0; f < frameCount; ++f) {
        for (int b = 0; b < binCount; ++b) {
            Complex c = z[static_cast<size_t>(b) * frameCount + f];
            if (b == 0 || b == binCount - 1) c = Complex(c.real(), 0.0f);  // irfft ignores these
            buffer_[2 * static_cast<size_t>(b)] = c.real();
            buffer_[2 * static_cast<size_t>(b) + 1] = c.imag();
        }
        fft_->fft.performRealOnlyInverseTransform(buffer_.data());
        const size_t start = static_cast<size_t>(f) * hop_;
        for (int i = 0; i < nfft_; ++i) {
            const double w = window_[static_cast<size_t>(i)];
            sum_[start + i] += static_cast<double>(buffer_[static_cast<size_t>(i)]) * scale * w;
            envelope_[start + i] += w * w;
        }
    }

    const size_t offset = static_cast<size_t>(nfft_ / 2);
    for (size_t i = 0; i < out.size(); ++i) {
        const size_t j = offset + i;
        if (j >= total) {
            out[i] = 0.0f;  // torch.istft pads with zeros past the last frame
            continue;
        }
        const double e = envelope_[j];
        out[i] = static_cast<float>(e > 1e-11 ? sum_[j] / e : sum_[j]);
    }
}

}  // namespace sinter::separation
