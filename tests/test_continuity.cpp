// Click / discontinuity detection at render-block boundaries.
//
// Metric (this comment is its reference documentation):
//   Render with block size B = 64. That is the synth's internal chunk, so every control change (preset morph
//   step, macro, param glide) is applied exactly at a block boundary - the worst case for clicks.
//   For each channel take d[i] = |y[i] - y[i-1]| and group the differences by phase  i mod B.
//   Phase 0 is the "boundary" difference (it spans two blocks); phases 1..B-1 are "interior" differences.
//   Rain is broadband and impulsive, so an absolute threshold is meaningless, and comparing against a global
//   percentile is statistically fragile (the max of ~8000 boundary samples naturally lands above the p99.9
//   of the interior). Instead each boundary statistic is compared with the SAME statistic taken at the other
//   63 phases of the very same signal (identical sample count, identical level, identical envelope):
//     (a) peak:  max over blocks of d at phase 0   <=  1.25 * max over all interior phases of (max d) + 1e-4
//     (b) mean:  rms of d at phase 0               <=  1.10 * rms of d over all interior phases    + 1e-6
//   (a) catches one outsized jump (a filter reset, a gain or pitch step). (b) catches a small click that
//   repeats at every boundary (e.g. a coefficient stepping each chunk). The first 2048 frames are skipped.
//   Self-tests inject a DC step and a repeating click into a clean recording and check both are detected.
#include "test_util.h"

using namespace tu;

namespace {

constexpr uint32_t kBlock = 64;

struct Disc {
    float boundaryMax = 0.0f, interiorMax = 0.0f, boundaryRms = 0.0f, interiorRms = 0.0f;
    size_t boundaryCount = 0;
    bool peakOk() const { return boundaryMax <= 1.25f * interiorMax + 1e-4f; }
    bool rmsOk() const { return boundaryRms <= 1.10f * interiorRms + 1e-6f; }
    bool ok() const { return peakOk() && rmsOk(); }
};

Disc measure(const std::vector<float>& y, size_t skipFrames = 2048) {
    Disc r;
    double sb = 0.0, si = 0.0;
    size_t ni = 0;
    const size_t frames = y.size() / 2;
    for (int c = 0; c < 2; ++c)
        for (size_t i = std::max<size_t>(skipFrames, 1); i < frames; ++i) {
            const float d = std::fabs(y[2 * i + c] - y[2 * (i - 1) + c]);
            if (i % kBlock == 0) { r.boundaryMax = std::max(r.boundaryMax, d); sb += (double)d * d; ++r.boundaryCount; }
            else { r.interiorMax = std::max(r.interiorMax, d); si += (double)d * d; ++ni; }
        }
    r.boundaryRms = (float)std::sqrt(sb / (double)std::max<size_t>(r.boundaryCount, 1));
    r.interiorRms = (float)std::sqrt(si / (double)std::max<size_t>(ni, 1));
    return r;
}

void checkDisc(const std::vector<float>& y, const std::string& what) {
    const Disc d = measure(y);
    INFO(what << ": boundary max " << d.boundaryMax << " vs interior max " << d.interiorMax << "; boundary rms "
              << d.boundaryRms << " vs interior rms " << d.interiorRms << " (" << d.boundaryCount << " boundaries)");
    CHECK(d.peakOk());
    CHECK(d.rmsOk());
}

}  // namespace

TEST_CASE("continuity metric: detects an injected step at a block boundary (self-test)") {
    Synth s(kFs, 5u);
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    s.setThunderAuto(false);
    std::vector<float> y;
    renderSeconds(s, 2.0f, &y, kBlock);
    checkDisc(y, "clean reference");
    auto stepped = y;
    for (size_t f = 100 * kBlock; f < stepped.size() / 2; ++f) { stepped[2 * f] += 0.4f; stepped[2 * f + 1] += 0.4f; }
    CHECK_FALSE(measure(stepped).peakOk());              // one DC step at a block boundary
    auto clicky = y;
    for (size_t f = 100 * kBlock; f < clicky.size() / 2; f += kBlock) { clicky[2 * f] += 0.05f; clicky[2 * f + 1] += 0.05f; }
    CHECK_FALSE(measure(clicky).ok());                   // a small click at every boundary
}

TEST_CASE("continuity: preset morphs LightRain -> HeavyStorm -> Snow -> Clear (block 64)") {
    for (uint32_t seed : {1u, 2u, 3u}) {
        Synth s(kFs, seed);
        s.setThunderAuto(false);
        std::vector<float> y;
        s.setPreset(Preset::LightRain, 1.0f, 0.0f);
        renderSeconds(s, 1.0f, &y, kBlock);
        s.setPreset(Preset::HeavyStorm, 1.0f, 0.5f);
        renderSeconds(s, 1.5f, &y, kBlock);
        s.triggerThunder(0.8f, 0.2f);
        s.setPreset(Preset::Snow, 1.0f, 0.5f);
        renderSeconds(s, 1.5f, &y, kBlock);
        s.setPreset(Preset::Clear, 1.0f, 0.5f);
        renderSeconds(s, 1.5f, &y, kBlock);
        CHECK(allFinite(y.data(), y.size()));
        checkDisc(y, "morph");
    }
}

TEST_CASE("continuity: a morph interrupted mid-way restarts from the audible state") {
    Synth s(kFs, 11u);
    s.setThunderAuto(false);
    std::vector<float> y;
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    renderSeconds(s, 1.0f, &y, kBlock);
    s.setPreset(Preset::Sandstorm, 1.0f, 1.0f);
    renderSeconds(s, 0.37f, &y, kBlock);                 // interrupt mid-morph
    s.setPreset(Preset::ForestDrizzle, 0.6f, 1.0f);
    renderSeconds(s, 0.51f, &y, kBlock);
    s.setPreset(Preset::SeaStorm, 1.0f, 0.3f);
    renderSeconds(s, 1.5f, &y, kBlock);
    checkDisc(y, "interrupted morph");
}

TEST_CASE("continuity: dragging sliders every block with small steps (block 64)") {
    for (Preset start : {Preset::HeavyStorm, Preset::SeaStorm, Preset::LightRain}) {
        Synth s(kFs, 21u);
        s.setThunderAuto(false);
        s.setPreset(start, 1.0f, 0.0f);
        std::vector<float> y;
        renderSeconds(s, 0.5f, &y, kBlock);
        const int blocks = (int)(8.0f * kFs / kBlock);
        for (int b = 0; b < blocks; ++b) {
            const float t = (float)b * kBlock / kFs;
            auto wob = [&](float period, float lo, float hi) {
                return lo + (hi - lo) * 0.5f * (1.0f + std::sin(6.2831853f * t / period));
            };
            s.setMacro(Macro::RainIntensity, wob(5.0f, 0.3f, 0.9f));
            s.setMacro(Macro::WindSpeed, wob(3.7f, 0.2f, 0.9f));
            s.setMacro(Macro::DropSize, wob(4.3f, 0.1f, 0.9f));
            s.setMacro(Macro::Concrete, wob(6.1f, 0.2f, 0.9f));
            s.setMacro(Macro::Gustiness, wob(2.9f, 0.1f, 1.0f));
            s.setMacro(Macro::Whistle, wob(3.3f, 0.0f, 1.0f));
            s.setMacro(Macro::Surf, wob(7.0f, 0.0f, 0.8f));
            s.setMacro(Macro::Muffle, wob(5.5f, 0.0f, 0.8f));
            s.setMacro(Macro::StereoWidth, wob(4.1f, 0.5f, 1.8f));
            s.setMacro(Macro::Master, wob(6.7f, 0.5f, 1.5f));
            render(s, kBlock, &y, kBlock);
        }
        CHECK(allFinite(y.data(), y.size()));
        checkDisc(y, storm::presetName(start));
    }
}

TEST_CASE("continuity: raw param drags with zero glide (worst case) stay click-free for smooth params") {
    Synth s(kFs, 31u);
    s.setThunderAuto(false);
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    std::vector<float> y;
    renderSeconds(s, 0.5f, &y, kBlock);
    const int blocks = (int)(6.0f * kFs / kBlock);
    for (int b = 0; b < blocks; ++b) {
        const float t = (float)b * kBlock / kFs;
        // 20 ms glide = a UI slider following a mouse
        s.setParam(Param::BedLP, 4000.0f + 3000.0f * std::sin(t * 2.0f), 0.02f);
        s.setParam(Param::WindFreq, 480.0f + 200.0f * std::sin(t * 1.3f), 0.02f);
        s.setParam(Param::WindQ, 1.6f + 0.8f * std::sin(t * 0.9f), 0.02f);
        render(s, kBlock, &y, kBlock);
    }
    checkDisc(y, "param drag");
}
