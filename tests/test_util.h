// Shared helpers for the stormsynth tests.
#pragma once
#include "doctest.h"
#include "stormsynth.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

namespace tu {

using storm::Macro;
using storm::Param;
using storm::Preset;
using storm::Synth;

constexpr float kFs = 48000.0f;

// Render `frames` frames in blocks of `block`, appending to `out` (interleaved stereo) when non-null.
inline void render(Synth& s, uint32_t frames, std::vector<float>* out = nullptr, uint32_t block = 480) {
    std::vector<float> tmp(2 * block);
    while (frames > 0) {
        uint32_t n = std::min(frames, block);
        s.render(tmp.data(), n);
        if (out) out->insert(out->end(), tmp.begin(), tmp.begin() + 2 * n);
        frames -= n;
    }
}
inline void renderSeconds(Synth& s, float sec, std::vector<float>* out = nullptr, uint32_t block = 480) {
    render(s, (uint32_t)(sec * kFs), out, block);
}

inline float peakOf(const float* x, size_t n) {
    float p = 0.0f;
    for (size_t i = 0; i < n; ++i) p = std::max(p, std::fabs(x[i]));
    return p;
}
inline bool allFinite(const float* x, size_t n) {
    for (size_t i = 0; i < n; ++i) if (!std::isfinite(x[i])) return false;
    return true;
}
inline uint32_t bitsOf(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

inline Preset presetAt(int i) { return (Preset)i; }

// Position of a macro value from a fraction f in [0,1] of its range.
inline float macroAt(Macro m, float f) {
    const auto& mi = storm::macroInfo(m);
    return mi.min + (mi.max - mi.min) * f;
}

// Hard output ceiling promised by the header comment (limiter + soft clipper).
constexpr float kPeakCeiling = 0.97f + 1e-6f;

}  // namespace tu
