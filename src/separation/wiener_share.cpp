#include "separation/wiener_share.h"

#include "separation/stft.h"

#include <algorithm>
#include <stdexcept>

namespace sinter::separation {

namespace {

constexpr int kFft = 4096;
constexpr int kHop = 1024;
constexpr int64_t kBlock = 256 * kHop;  // 5.9 s at 44.1 kHz
constexpr int64_t kMargin = kFft;       // whole hops, so every block keeps the song's frame grid
constexpr float kSilentPower = 1e-20f;

}  // namespace

bool wienerShare(const Planar& source, std::span<const Planar* const> estimates, std::vector<Planar>& parts,
                 const Progress& progress)
{
    const size_t K = estimates.size();
    if (K == 0) throw std::invalid_argument("wienerShare: no estimates");
    const size_t C = source.size();
    const int64_t L = C == 0 ? 0 : static_cast<int64_t>(source[0].size());
    for (const Planar* e : estimates)
        if (e->size() != C || (C > 0 && static_cast<int64_t>((*e)[0].size()) != L))
            throw std::invalid_argument("wienerShare: estimates must match the source");
    parts.assign(K, Planar(C, std::vector<float>(static_cast<size_t>(L), 0.0f)));

    Stft stft(kFft, kHop, false);
    std::vector<float> segment, out;
    std::vector<Complex> mixSpec, estSpec;
    std::vector<std::vector<float>> power(K);
    std::vector<float> total;
    const int blocks = static_cast<int>((L + kBlock - 1) / kBlock);
    int done = 0;
    for (size_t c = 0; c < C; ++c) {
        for (int64_t start = 0; start < L; start += kBlock) {
            const int64_t a = std::max<int64_t>(0, start - kMargin);
            const int64_t b = std::min(L, start + kBlock + kMargin);
            // At least one FFT long (zeros after a very short song; cut off again below).
            const int64_t n = std::max<int64_t>(b - a, kFft + 1);
            const int frames = stft.frames(n);
            const size_t bins = static_cast<size_t>(stft.bins());
            const size_t cells = bins * static_cast<size_t>(frames);
            auto load = [&](const std::vector<float>& x) {
                segment.assign(static_cast<size_t>(n), 0.0f);
                std::copy(x.begin() + a, x.begin() + b, segment.begin());
            };

            total.assign(cells, 0.0f);
            estSpec.resize(cells);
            for (size_t k = 0; k < K; ++k) {
                load((*estimates[k])[c]);
                stft.forward(segment, estSpec);
                power[k].resize(cells);
                for (size_t i = 0; i < cells; ++i) {
                    power[k][i] = std::norm(estSpec[i]);
                    total[i] += power[k][i];
                }
            }
            load(source[c]);
            mixSpec.resize(cells);
            stft.forward(segment, mixSpec);
            out.resize(static_cast<size_t>(n));
            const int64_t keepEnd = std::min(L, start + kBlock);
            for (size_t k = 0; k < K; ++k) {
                for (size_t i = 0; i < cells; ++i) {
                    const float share = total[i] > kSilentPower ? power[k][i] / total[i] : (k == 0 ? 1.0f : 0.0f);
                    estSpec[i] = mixSpec[i] * share;
                }
                stft.inverse(estSpec, frames, out);
                std::copy(out.begin() + (start - a), out.begin() + (keepEnd - a), parts[k][c].begin() + start);
            }
            if (progress && !progress(++done, blocks * static_cast<int>(C))) return false;
        }
    }
    return true;
}

}  // namespace sinter::separation
