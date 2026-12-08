#include "test_util.h"
using namespace tu;

TEST_CASE("idle(): true on a fresh synth, false while weather plays, true after Clear fades and tails decay") {
    Synth s(kFs, 17u);
    CHECK(s.idle());
    renderSeconds(s, 0.1f);
    CHECK(s.idle());

    s.setPreset(Preset::HeavyStorm, 1.0f, 0.5f);
    renderSeconds(s, 2.0f);
    CHECK_FALSE(s.idle());
    s.triggerThunder(0.9f, 0.0f);
    renderSeconds(s, 1.0f);
    CHECK_FALSE(s.idle());

    s.setPreset(Preset::Clear, 1.0f, 1.0f);
    renderSeconds(s, 1.5f);          // fade done; thunder (<= 20 s) and impact tails may still ring
    renderSeconds(s, 25.0f);
    CHECK(s.idle());

    std::vector<float> y;
    renderSeconds(s, 1.0f, &y);
    CHECK(s.idle());
    CHECK(peakOf(y.data(), y.size()) == 0.0f);
}

TEST_CASE("idle(): sticks while a setParam glide is running, clears when it ends") {
    Synth s(kFs, 18u);
    s.setParam(Param::BedGain, 0.5f, 0.2f);
    renderSeconds(s, 0.5f);
    CHECK_FALSE(s.idle());
    s.setParam(Param::BedGain, 0.0f, 0.2f);
    renderSeconds(s, 1.0f);
    CHECK(s.idle());
}

TEST_CASE("idle(): a lone thunder roll on an otherwise clear synth keeps it busy, then lets go") {
    Synth s(kFs, 19u);
    s.triggerThunder(0.5f, 0.0f);
    renderSeconds(s, 0.5f);
    CHECK_FALSE(s.idle());
    renderSeconds(s, 25.0f);
    CHECK(s.idle());
}

TEST_CASE("discardTransientEvents() silences tails but keeps the weather") {
    Synth s(kFs, 20u);
    s.setThunderAuto(false);
    s.setPreset(Preset::Overcast, 1.0f, 0.0f);
    s.triggerThunder(0.2f, 0.0f);
    renderSeconds(s, 0.2f);
    s.discardTransientEvents();
    std::vector<float> y;
    renderSeconds(s, 0.5f, &y);
    CHECK(peakOf(y.data(), y.size()) > 0.001f);   // wind still there
    CHECK_FALSE(s.idle());
}
