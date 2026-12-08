#include "test_util.h"
using namespace tu;

namespace {
struct Rnd {
    uint64_t s;
    uint32_t u32() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
    float uni() { return (float)(u32() & 0xFFFFFF) / 16777216.0f; }
    int below(int n) { return (int)(u32() % (uint32_t)n); }
};

float wild(Rnd& r, float lo, float hi) {   // mostly in range, sometimes extreme / non-finite
    switch (r.below(12)) {
    case 0: return lo;
    case 1: return hi;
    case 2: return lo - 1000.0f;
    case 3: return hi + 1000.0f;
    case 4: return NAN;
    case 5: return r.below(2) ? INFINITY : -INFINITY;
    default: return lo + (hi - lo) * r.uni();
    }
}
}  // namespace

TEST_CASE("stress: 10 minutes at 48 kHz with randomised control changes - finite and peak <= 0.97") {
    auto* sp = new Synth(kFs, 31337u);
    Synth& s = *sp;
    Rnd r{0x2545F4914F6CDD1DULL};
    const uint32_t totalFrames = (uint32_t)(600.0f * kFs);
    uint32_t done = 0;
    float peak = 0.0f;
    bool finite = true;
    long thunders = 0;
    std::vector<float> buf(2 * 2048);
    while (done < totalFrames) {
        // control changes (every block)
        const int nChanges = r.below(4);
        for (int c = 0; c < nChanges; ++c) {
            switch (r.below(10)) {
            case 0:
                if (r.below(4) == 0)
                    s.setPreset(presetAt(r.below(storm::kNumPresets)), wild(r, 0.0f, 1.0f),
                                r.below(3) == 0 ? -1.0f : r.uni() * 2.0f);
                break;
            case 1: case 2: { Macro m = (Macro)r.below(storm::kNumMacros); const auto& mi = storm::macroInfo(m);
                              s.setMacro(m, wild(r, mi.min, mi.max)); } break;
            case 3: case 4: { int i = r.below(storm::kNumParams); const auto& pi = storm::paramInfo(i);
                              s.setParam((Param)i, wild(r, pi.min, pi.max), r.below(3) == 0 ? 0.0f : r.uni()); } break;
            case 5: s.triggerThunder(r.uni(), r.below(3) == 0 ? NAN : r.uni() * 2.0f - 1.0f); ++thunders; break;
            case 6: s.setMuffle(wild(r, 0.0f, 1.0f), r.uni() * 2.0f); break;
            case 7: s.setDuck(wild(r, 0.0f, 1.0f), r.uni() * 1.0f); break;
            case 8: s.setStereoWidth(wild(r, 0.0f, 2.0f)); break;
            case 9: s.setMasterGain(wild(r, 0.0f, 4.0f)); break;
            }
        }
        const uint32_t n = std::min<uint32_t>(totalFrames - done, 1u + (uint32_t)r.below(2048));
        s.render(buf.data(), n);
        if (!allFinite(buf.data(), 2 * n)) finite = false;
        peak = std::max(peak, peakOf(buf.data(), 2 * n));
        done += n;
        if (!finite) break;
    }
    INFO("peak " << peak << ", thunder triggers " << thunders);
    CHECK(finite);
    CHECK(peak <= kPeakCeiling);
    CHECK(thunders > 1000);
    // the live params stay finite and inside their ranges too
    for (int i = 0; i < storm::kNumParams; ++i) {
        INFO(std::string(storm::paramInfo(i).name));
        const float v = s.getParam((Param)i);
        CHECK(std::isfinite(v));
        CHECK(v >= storm::paramInfo(i).min - 1e-3f * std::fabs(storm::paramInfo(i).max));
        CHECK(v <= storm::paramInfo(i).max * 1.001f + 1e-6f);
    }
    delete sp;
}

TEST_CASE("peak: master 4 + HeavyStorm + close thunder stays <= 0.97") {
    Synth s(kFs, 8u);
    s.setMasterGain(4.0f);
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    s.setMacro(Macro::ThunderRate, 10.0f);
    s.setMacro(Macro::ThunderDistance, 0.0f);
    s.setParam(Param::ThunderGain, 2.0f, 0.0f);
    std::vector<float> y;
    for (int sec = 0; sec < 30; ++sec) {
        if (sec % 3 == 0) { s.triggerThunder(0.0f, 0.0f); s.triggerThunder(0.05f, -1.0f); s.triggerThunder(0.1f, 1.0f); }
        y.clear();
        renderSeconds(s, 1.0f, &y);
        REQUIRE(allFinite(y.data(), y.size()));
        REQUIRE(peakOf(y.data(), y.size()) <= kPeakCeiling);
    }
}

TEST_CASE("peak: every macro at maximum, master 4, width 2, every preset") {
    for (int pi = 1; pi < storm::kNumPresets; ++pi) {
        Synth s(kFs, 12u + (uint32_t)pi);
        s.setPreset(presetAt(pi), 1.0f, 0.0f);
        for (int mi = 0; mi < storm::kNumMacros; ++mi) s.setMacro((Macro)mi, storm::macroInfo(mi).max);
        s.setMasterGain(4.0f);
        std::vector<float> y;
        renderSeconds(s, 0.2f);
        s.triggerThunder(0.0f, 0.0f);
        renderSeconds(s, 6.0f, &y);
        INFO(std::string(storm::presetName(presetAt(pi))));
        CHECK(allFinite(y.data(), y.size()));
        CHECK(peakOf(y.data(), y.size()) <= kPeakCeiling);
    }
}

TEST_CASE("duck = 1 and master = 0 give exact silence") {
    Synth s(kFs, 3u);
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    s.setDuck(1.0f, 0.01f);
    renderSeconds(s, 1.0f);
    std::vector<float> y;
    renderSeconds(s, 0.5f, &y);
    CHECK(peakOf(y.data(), y.size()) == 0.0f);
    s.setDuck(0.0f, 0.01f);
    s.setMasterGain(0.0f);
    renderSeconds(s, 1.0f);
    y.clear();
    renderSeconds(s, 0.5f, &y);
    CHECK(peakOf(y.data(), y.size()) == 0.0f);
}

TEST_CASE("sample rates other than 48 kHz stay finite and bounded") {
    for (float fs : {8000.5f, 22050.0f, 44100.0f, 96000.0f, 192000.0f}) {
        Synth s(fs, 6u);
        s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
        s.triggerThunder(0.1f, 0.0f);
        std::vector<float> y(2 * (size_t)(fs * 3));
        s.render(y.data(), (uint32_t)(fs * 3));
        INFO("fs " << fs);
        CHECK(allFinite(y.data(), y.size()));
        CHECK(peakOf(y.data(), y.size()) <= kPeakCeiling);
        CHECK(peakOf(y.data(), y.size()) > 0.01f);
    }
}
