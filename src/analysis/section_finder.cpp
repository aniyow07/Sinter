#include "analysis/section_finder.h"

#include "audio/audio_file.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace sinter::analysis {

namespace {

int ceilDiv(int a, int b) { return (a + b - 1) / b; }

}  // namespace

std::vector<float> frontChunked(const EncoderNetworks& net, std::span<const float> mel, int frames,
                                const SectionConfig& c, int& steps)
{
    if (c.frontChunk % c.subsample != 0 || c.frontContext % c.subsample != 0)
        throw std::invalid_argument("frontChunked: chunk and context must be multiples of the subsampling");
    const auto bands = static_cast<size_t>(c.melBands);
    const auto width = static_cast<size_t>(c.width);
    std::vector<float> out;
    out.reserve(static_cast<size_t>(ceilDiv(frames, c.subsample)) * width);
    std::vector<float> slice;
    for (int a = 0; a < frames; a += c.frontChunk) {
        const int b = std::min(a + c.frontChunk, frames);
        const int lo = std::max(0, a - c.frontContext);
        const int hi = std::min(frames, b + c.frontContext);
        const auto n = static_cast<size_t>(hi - lo);
        slice.resize(bands * n);
        for (size_t band = 0; band < bands; ++band)
            std::copy_n(mel.begin() + static_cast<ptrdiff_t>(band * static_cast<size_t>(frames) + static_cast<size_t>(lo)),
                        n, slice.begin() + static_cast<ptrdiff_t>(band * n));
        int chunkSteps = 0;
        const std::vector<float> hidden = net.front(slice, hi - lo, chunkSteps);
        const int first = (a - lo) / c.subsample;
        const int count = ceilDiv(b, c.subsample) - a / c.subsample;
        if (first + count > chunkSteps) throw std::runtime_error("frontChunked: front end returned too few steps");
        out.insert(out.end(), hidden.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(first) * width),
                   hidden.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(first + count) * width));
    }
    steps = static_cast<int>(out.size() / width);
    return out;
}

std::vector<float> embed(const EncoderNetworks& net, std::span<const float> wave, const SectionConfig& c, int& steps)
{
    int frames = 0;
    const std::vector<float> mel = net.mel(wave, frames);
    const std::vector<float> hidden = frontChunked(net, mel, frames, c, steps);
    return net.encoder(hidden, steps);
}

namespace {

// One 420 s window starting at `startSecond`: [step][4 * width], infer.py's inner loop.
std::vector<float> windowEmbeddings(std::span<const float> audio, int startSecond, const SectionNetworks& nets,
                                    const SectionConfig& c, int& steps)
{
    const auto sr = static_cast<size_t>(c.sampleRate);
    const size_t n = audio.size();
    const size_t windowEnd = std::min(static_cast<size_t>(startSecond + c.windowSeconds) * sr, n);
    const auto window = audio.subspan(static_cast<size_t>(startSecond) * sr, windowEnd - static_cast<size_t>(startSecond) * sr);

    struct Part {
        std::vector<float> values;
        int steps = 0;
    };
    Part muqLong, fmLong, muqPieces, fmPieces;
    muqLong.values = embed(nets.muq, window, c, muqLong.steps);
    fmLong.values = embed(nets.musicfm, window, c, fmLong.steps);
    for (int piece = startSecond; piece < startSecond + c.windowSeconds; piece += c.pieceSeconds) {
        const size_t a = static_cast<size_t>(piece) * sr;
        const size_t b = std::min({static_cast<size_t>(piece + c.pieceSeconds) * sr, n, windowEnd});
        if (a >= n) break;
        if (b - a <= 1024) continue;
        for (auto [net, part] : {std::pair{&nets.muq, &muqPieces}, std::pair{&nets.musicfm, &fmPieces}}) {
            int pieceSteps = 0;
            const std::vector<float> e = embed(*net, audio.subspan(a, b - a), c, pieceSteps);
            part->values.insert(part->values.end(), e.begin(), e.end());
            part->steps += pieceSteps;
        }
    }
    const Part* parts[] = {&fmPieces, &muqPieces, &fmLong, &muqLong};  // SongFormer's order
    int shortest = std::numeric_limits<int>::max(), longest = 0;
    for (const Part* p : parts) {
        shortest = std::min(shortest, p->steps);
        longest = std::max(longest, p->steps);
    }
    if (longest - shortest > 4) throw std::runtime_error("sections: embedding lengths differ too much");
    const auto width = static_cast<size_t>(c.width);
    std::vector<float> out(static_cast<size_t>(shortest) * 4 * width);
    for (size_t t = 0; t < static_cast<size_t>(shortest); ++t)
        for (size_t p = 0; p < 4; ++p)
            std::copy_n(parts[p]->values.begin() + static_cast<ptrdiff_t>(t * width), width,
                        out.begin() + static_cast<ptrdiff_t>((t * 4 + p) * width));
    steps = shortest;
    return out;
}

}  // namespace

void songLogits(std::span<const float> mono, const SectionNetworks& nets, const SectionConfig& c,
                std::vector<double>& boundary, std::vector<double>& labels)
{
    const auto sr = static_cast<size_t>(c.sampleRate);
    const size_t n = mono.size();
    const auto k = c.labels.size();
    const int totalSeconds = static_cast<int>(n / sr) / c.windowSeconds * c.windowSeconds + c.windowSeconds;
    const auto total = static_cast<size_t>(std::ceil(totalSeconds * c.frameRate));
    std::vector<double> function(total * k, 0.0), bound(total, 0.0), counts(total, 0.0);
    size_t length = 0;
    for (int start = 0; static_cast<size_t>(start) * sr < n; start += c.windowSeconds) {
        if (std::min(static_cast<size_t>(start + c.windowSeconds) * sr, n) - static_cast<size_t>(start) * sr <= 1024)
            break;  // infer.py would loop forever here; a last sliver under 43 ms adds nothing
        int steps = 0;
        const std::vector<float> embeddings = windowEmbeddings(mono, start, nets, c, steps);
        std::vector<float> b, f;
        nets.head(embeddings, steps, b, f);
        const auto first = static_cast<size_t>(start * c.frameRate);
        const size_t count = std::min(static_cast<size_t>(std::ceil(c.windowSeconds * c.frameRate)), b.size());
        for (size_t i = 0; i < count && first + i < total; ++i) {
            bound[first + i] = b[i];
            for (size_t j = 0; j < k; ++j) function[(first + i) * k + j] += f[i * k + j];
            counts[first + i] += 1.0;
        }
        length += count;
    }
    length = std::min(length, total);
    boundary.assign(length, 0.0);
    labels.assign(length * k, 0.0);
    for (size_t i = 0; i < length; ++i) {
        const double m = std::max(counts[i], 1.0);  // a frame no window reached stays 0 (infer.py: 0 / 0)
        boundary[i] = bound[i] / m;
        for (size_t j = 0; j < k; ++j) labels[i * k + j] = function[i * k + j] / m;
    }
}

std::vector<double> localMaxima(std::span<const double> x, int size)
{
    const int half = size / 2;
    const auto n = static_cast<int>(x.size());
    std::vector<double> out(x.size(), 0.0);
    for (int i = 0; i < n; ++i) {
        double m = -std::numeric_limits<double>::infinity();
        for (int j = std::max(0, i - half); j <= std::min(n - 1, i + half); ++j) m = std::max(m, x[static_cast<size_t>(j)]);
        if (x[static_cast<size_t>(i)] == m) out[static_cast<size_t>(i)] = x[static_cast<size_t>(i)];
    }
    return out;
}

std::vector<double> peakPicking(std::span<const double> a, int past, int future)
{
    const auto n = static_cast<int>(a.size());
    auto at = [&](int i) { return i < 0 || i >= n ? 0.0 : a[static_cast<size_t>(i)]; };  // zero padding
    std::vector<double> out(a.size(), 0.0);
    for (int i = 0; i < n; ++i) {
        const double v = a[static_cast<size_t>(i)];
        if (!(v > 0.0)) continue;
        double m = 0.0;
        for (int j = i - past; j <= i + future; ++j) m = std::max(m, at(j));
        if (v != m) continue;
        double pastSum = 0.0, futureSum = 0.0;
        for (int j = i - past; j < i; ++j) pastSum += at(j);
        for (int j = i + 1; j <= i + future; ++j) futureSum += at(j);
        out[static_cast<size_t>(i)] = v - (pastSum / past + futureSum / future) / 2.0;
    }
    return out;
}

std::vector<SectionPoint> ruleCleanup(std::vector<SectionPoint> r)
{
    auto erase = [&](size_t i) { r.erase(r.begin() + static_cast<ptrdiff_t>(i)); };
    while (r.size() > 2 && r[1].time - r[0].time < 1.0) {  // first segment under 1 s: takes the next label
        r[0].label = r[1].label;
        erase(1);
    }
    while (r.size() > 2 && r[r.size() - 1].time - r[r.size() - 2].time < 1.0) erase(r.size() - 2);
    while (r.size() > 2 && r[0].label == r[1].label && r[1].time <= 10.0) erase(1);
    while (r.size() > 2 && r[r.size() - 2].label == r[r.size() - 3].label && r[r.size() - 1].time - r[r.size() - 2].time <= 10.0)
        erase(r.size() - 2);
    return r;
}

std::vector<Section> sectionsFromLogits(std::span<const double> boundary, std::span<const double> labels,
                                        const SectionConfig& c)
{
    const size_t t = boundary.size();
    const size_t k = c.labels.size();
    if (t == 0) return {};
    std::vector<double> prob(t);
    for (size_t i = 0; i < t; ++i) prob[i] = 1.0 / (1.0 + std::exp(-boundary[i]));
    const int window = static_cast<int>(c.peakWindowSeconds * c.frameRate);
    const std::vector<double> candidates = peakPicking(localMaxima(prob, c.localMaximaSize), window, window);

    std::vector<size_t> frames;
    for (size_t i = 0; i < t; ++i)
        if (candidates[i] > 0.0) frames.push_back(i);
    const double duration = static_cast<double>(t) / c.frameRate;
    std::vector<double> times;
    for (size_t f : frames) times.push_back(static_cast<double>(f) / c.frameRate);
    if (times.empty() || times.front() != 0.0) times.insert(times.begin(), 0.0);
    if (times.back() != duration) times.push_back(duration);

    // Segment s covers frames [cut s-1, cut s); its label: the largest mean softmax probability.
    std::vector<size_t> cuts;
    for (size_t f : frames)
        if (f > 0) cuts.push_back(f);
    cuts.push_back(t);
    std::vector<SectionPoint> points;
    size_t begin = 0;
    std::vector<double> mean(k), p(k);
    for (size_t s = 0; s + 1 < times.size() && s < cuts.size(); ++s) {
        std::fill(mean.begin(), mean.end(), 0.0);
        for (size_t i = begin; i < cuts[s]; ++i) {
            const double* row = labels.data() + i * k;
            const double top = *std::max_element(row, row + k);
            double sum = 0.0;
            for (size_t j = 0; j < k; ++j) sum += p[j] = std::exp(row[j] - top);
            for (size_t j = 0; j < k; ++j) mean[j] += p[j] / sum;
        }
        const size_t best = static_cast<size_t>(std::max_element(mean.begin(), mean.end()) - mean.begin());
        points.push_back({times[s], c.labels[best]});
        begin = cuts[s];
    }
    points.push_back({times.back(), "end"});
    points = ruleCleanup(std::move(points));

    std::vector<Section> sections;
    for (size_t i = 0; i + 1 < points.size(); ++i) sections.push_back({points[i].time, points[i + 1].time, points[i].label});
    return sections;
}

std::vector<Section> findSections(std::span<const float> mono, const SectionNetworks& nets, const SectionConfig& c)
{
    std::vector<double> boundary, labels;
    songLogits(mono, nets, c, boundary, labels);
    return sectionsFromLogits(boundary, labels, c);
}

std::vector<float> sectionInput(const separation::Planar& channels, double sampleRate, const SectionConfig& c)
{
    if (channels.empty()) return {};
    AudioData mono;
    mono.sampleRate = sampleRate;
    mono.channels.assign(1, std::vector<float>(channels[0].size(), 0.0f));
    const float scale = 1.0f / static_cast<float>(channels.size());
    for (const auto& channel : channels)
        for (size_t i = 0; i < channel.size(); ++i) mono.channels[0][i] += channel[i] * scale;
    AudioData resampled = resample(mono, c.sampleRate);
    return std::move(resampled.channels[0]);
}

std::vector<BarSection> snapToBars(std::span<const Section> sections, std::span<const double> barStarts)
{
    if (sections.empty() || barStarts.empty()) return {};
    const auto bars = static_cast<int>(barStarts.size());
    auto nearestBar = [&](double t) {
        const auto it = std::lower_bound(barStarts.begin(), barStarts.end(), t);
        const auto after = static_cast<int>(it - barStarts.begin());
        if (after == 0) return 0;
        if (after == bars) return bars - 1;
        return t - barStarts[static_cast<size_t>(after - 1)] <= barStarts[static_cast<size_t>(after)] - t ? after - 1 : after;
    };
    std::vector<BarSection> out;
    for (size_t i = 0; i < sections.size(); ++i) {
        const int start = i == 0 ? 0 : nearestBar(sections[i].start);
        const int end = i + 1 == sections.size() ? bars : nearestBar(sections[i].end);
        if (end <= start) continue;
        out.push_back({start, end, sections[i].label, static_cast<int>(i)});
    }
    // A dropped section leaves a gap: the next section starts where the previous one ends.
    for (size_t i = 1; i < out.size(); ++i) out[i].startBar = out[i - 1].endBar;
    return out;
}

}  // namespace sinter::analysis
