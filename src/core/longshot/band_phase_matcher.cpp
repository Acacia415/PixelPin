#include "longshot_internal.hpp"

#include <array>
#include <cmath>

namespace swooframe::core::longshot {
namespace {

struct Grade {
    double loss = 1.0;
    double mismatch = 1.0;
    double residual = 255.0;
};

struct Candidate {
    int offset;
    double score;
};

Grade measure(const GrayFrame& before, const GrayFrame& after, const FixedRegions& fixed,
              double offset, int rowSamples, int laneSamples) {
    const int top = fixed.along.first;
    const int bottom = before.length - 1 - fixed.along.last;
    const auto begin = std::max(top, static_cast<int>(std::ceil(top - offset)));
    const auto end = std::min(bottom, static_cast<int>(std::floor(bottom - offset))) + 1;
    const int length = end - begin;
    const int overlapFloor = static_cast<int>((int64_t(before.length) * 15 + 99) / 100);
    const int minimum = std::max(std::clamp(before.length / 3, 2, 8), overlapFloor);
    const int left = fixed.cross.first;
    const int right = before.lanes - fixed.cross.last;
    if (length < minimum || right <= left) return {};

    const int yStep = std::max(1, (length + rowSamples - 1) / rowSamples);
    const int xStep = std::max(1, (right - left + laneSamples - 1) / laneSamples);
    const int whole = static_cast<int>(std::floor(offset));
    const double fraction = offset - whole;
    double residual = 0;
    int mismatches = 0, detail = 0, count = 0;
    for (int y = begin + yStep / 2; y < end; y += yStep) {
        const auto* recent = after.samples.data() + static_cast<std::size_t>(y) * after.lanes;
        const auto* old = before.samples.data() + static_cast<std::size_t>(y + whole) * before.lanes;
        const auto* lower = fraction > 0 ? old + before.lanes : old;
        const auto* adjacent = recent + (y + 1 < end ? after.lanes : 0);
        for (int x = left + xStep / 2; x < right; x += xStep) {
            const double reference = old[x] + fraction * (int(lower[x]) - old[x]);
            const auto error = std::abs(reference - recent[x]);
            ++count;
            const int neighbor = x + 1 < right ? x + 1 : x;
            const int contrast = std::abs(int(old[neighbor]) - old[x]) +
                                 std::abs(int(recent[neighbor]) - recent[x]) +
                                 std::abs(int(adjacent[x]) - recent[x]);
            if (contrast < 6 && error < 6) continue;
            ++detail;
            residual += std::min(48.0, error);
            mismatches += error > 10;
        }
    }
    if (!count) return {};
    const auto weighted = static_cast<double>(std::max(detail, std::max(1, count / 50)));
    const double bad = mismatches / weighted;
    const double average = residual / weighted;
    return {0.75 * bad + 0.25 * average / 48.0, bad, average};
}

bool nearlySame(const GrayFrame& a, const GrayFrame& b, const FixedRegions& fixed, std::stop_token stop) {
    const auto columns = a.lanes - fixed.cross.first - fixed.cross.last;
    const auto rows = a.length - fixed.along.first - fixed.along.last;
    if (columns <= 0 || rows <= 0) return false;
    unsigned changed = 0;
    const auto count = static_cast<uint64_t>(rows) * columns;
    const auto limit = count * 12 / 1000;
    for (int y = fixed.along.first; y < a.length - fixed.along.last; ++y) {
        if ((y & 127) == 0 && stop.stop_requested()) return false;
        for (int x = fixed.cross.first; x < a.lanes - fixed.cross.last; ++x) {
            changed += std::abs(int(a.at(y, x)) - b.at(y, x)) > 7;
            if (changed > limit) return false;
        }
    }
    return true;
}

Match search(const GrayFrame& before, const GrayFrame& after, const FixedRegions& fixed, std::stop_token stop) {
    if (nearlySame(before, after, fixed, stop)) return {0.0, 1.0f, fixed};
    if (stop.stop_requested()) return {};
    const int maxOffset = static_cast<int>(int64_t(before.length) * 65 / 100);
    if (maxOffset < 1) return {{}, 0, fixed};
    const auto penalty = [length = before.length](double offset) { return 0.02 * std::abs(offset) / length; };
    constexpr std::size_t shortlist = 10;
    std::vector<Candidate> coarse;
    coarse.reserve(shortlist + 1);
    for (int offset = -maxOffset; offset <= maxOffset; ++offset) {
        if ((offset & 31) == 0 && stop.stop_requested()) return {};
        if (!offset) continue;
        const auto loss = measure(before, after, fixed, offset, 40, 18).loss + penalty(offset);
        const auto at = std::lower_bound(coarse.begin(), coarse.end(), loss,
            [](const Candidate& candidate, double score) { return candidate.score < score; });
        if (coarse.size() < shortlist || at != coarse.end()) {
            coarse.insert(at, {offset, loss});
            if (coarse.size() > shortlist) coarse.pop_back();
        }
    }

    int bestOffset = 0;
    double bestRank = 1.02;
    Grade best;
    std::vector<int> assessed;
    assessed.reserve(shortlist * 3);
    for (const auto& candidate : coarse) {
        for (int offset = candidate.offset - 1; offset <= candidate.offset + 1; ++offset) {
            if (stop.stop_requested()) return {};
            if (offset == 0 || std::abs(offset) > maxOffset || std::find(assessed.begin(), assessed.end(), offset) != assessed.end())
                continue;
            assessed.push_back(offset);
            const auto sample = measure(before, after, fixed, offset, 160, 110);
            const auto rank = sample.loss + penalty(offset);
            if (rank < bestRank) {
                bestRank = rank;
                best = sample;
                bestOffset = offset;
            }
        }
    }

    if (!bestOffset) return {{}, 0, fixed};
    double refinedOffset = bestOffset;
    if (best.residual > 0.5 && best.loss < 0.48) {
        // Evaluate fractional positions against the existing strip by linear interpolation.
        for (const auto fraction : {-0.5, -0.25, 0.25, 0.5}) {
            const auto offset = bestOffset + fraction;
            if (std::abs(offset) > maxOffset || stop.stop_requested()) continue;
            const auto sample = measure(before, after, fixed, offset, 160, 110);
            const auto rank = sample.loss + penalty(offset);
            if (rank < bestRank) {
                bestRank = rank;
                best = sample;
                refinedOffset = offset;
            }
        }
    }

    const float confidence = static_cast<float>(std::clamp(1.0 - best.mismatch, 0.0, 1.0));
    if (best.mismatch >= 0.30 || stop.stop_requested()) return {{}, confidence, fixed};
    return {refinedOffset, confidence, fixed};
}

}  // namespace

Match matchFrames(const GrayFrame& before, const GrayFrame& after,
                  const LongShotConfig& config, std::stop_token stop) {
    if (stop.stop_requested() || before.samples.empty() || after.samples.empty() ||
        before.length != after.length || before.lanes != after.lanes) return {};
    if (nearlySame(before, after, {}, stop)) return {0.0, 1.0f, {}};
    if (stop.stop_requested()) return {};
    const auto fixed = fixedRegions(before, after, config, stop);
    auto match = search(before, after, fixed, stop);
    if (match.shift || stop.stop_requested()) return match;
    if (fixed.along.first || fixed.along.last || fixed.cross.first || fixed.cross.last) {
        auto fallback = search(before, after, {}, stop);
        if (fallback.shift || fallback.confidence > match.confidence) return fallback;
    }
    return match;
}

}  // namespace swooframe::core::longshot
