#pragma once

// Short-time Fourier transform with torch.stft / torch.istft semantics, as the stem
// models were trained with: periodic Hann window, center=True with reflect padding,
// one-sided spectrum, optionally "normalized" (scaled by 1/sqrt(nfft)).
// Not thread safe: one Stft per thread. Allocates: background threads only.

#include <complex>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace sinter::separation {

using Complex = std::complex<float>;

// Copies `x` with `left`/`right` samples of reflection on each side, like numpy
// np.pad(mode="reflect") (the edge sample is not repeated). Needs left, right < x.size().
void reflectPad(std::span<const float> x, int left, int right, std::vector<float>& out);

class Stft {
public:
    Stft(int nfft, int hop, bool normalized);
    ~Stft();
    Stft(const Stft&) = delete;
    Stft& operator=(const Stft&) = delete;

    int nfft() const { return nfft_; }
    int hop() const { return hop_; }
    int bins() const { return nfft_ / 2 + 1; }
    int frames(int64_t length) const { return 1 + static_cast<int>(length / hop_); }

    // One channel of audio -> spectrogram `out[bin * frames + frame]` (bins() x frames(x.size())).
    // Needs x.size() > nfft / 2.
    void forward(std::span<const float> x, std::span<Complex> out);

    // Inverse of forward(): spectrogram (bins() x frames) -> `out.size()` samples.
    // Like torch.istft(center=True, length=out.size()): window-squared normalisation,
    // zeros past the last frame. The imaginary parts of the DC and Nyquist bins are ignored.
    void inverse(std::span<const Complex> z, int frames, std::span<float> out);

private:
    struct Fft;
    int nfft_;
    int hop_;
    bool normalized_;
    std::unique_ptr<Fft> fft_;
    std::vector<float> window_;
    std::vector<float> padded_;
    std::vector<float> buffer_;     // 2 * nfft, for the in-place real FFT
    std::vector<double> sum_;       // overlap-add accumulator
    std::vector<double> envelope_;  // sum of squared windows
};

}  // namespace sinter::separation
