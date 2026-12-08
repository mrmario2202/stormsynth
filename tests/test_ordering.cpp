// Control-plane ordering and idle() regressions (found in review).
#include "doctest.h"
#include "stormsynth.h"
#include <vector>

using namespace storm;

TEST_CASE("idle() turns false as soon as a control call can make sound") {
    Synth s(48000.0f, 1);
    CHECK(s.idle());
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    CHECK_FALSE(s.idle());   // a host that skips render() while idle() must still pick this up

    Synth t(48000.0f, 2);
    t.triggerThunder(0.3f, 0.0f);
    CHECK_FALSE(t.idle());

    Synth u(48000.0f, 3);
    u.setMacro(Macro::WindSpeed, 0.5f);
    CHECK_FALSE(u.idle());
}

TEST_CASE("param edits after setPreset survive; edits before it are discarded") {
    std::vector<float> buf(2 * 256);
    Synth s(48000.0f, 4);
    s.render(buf.data(), 256);
    // both calls land between two render blocks
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    s.setParam(Param::BedHP, 400.0f, 0.0f);
    s.render(buf.data(), 256);
    CHECK(s.getParam(Param::BedHP) == doctest::Approx(400.0f));
    CHECK(s.paramTarget(Param::BedHP) == doctest::Approx(400.0f));

    s.setParam(Param::BedHP, 1234.0f, 0.0f);       // superseded by the next preset
    s.setPreset(Preset::LightRain, 1.0f, 0.0f);
    s.render(buf.data(), 256);
    CHECK(s.getParam(Param::BedHP) == doctest::Approx(700.0f));
    CHECK(s.paramTarget(Param::BedHP) == doctest::Approx(700.0f));

    // many presets in a row (epoch counter advances), edit still applies to the last one
    for (int k = 0; k < 300; ++k) s.setPreset((Preset)(1 + k % 10), 1.0f, 0.0f);
    s.setParam(Param::WindQ, 3.0f, 0.0f);
    s.render(buf.data(), 64);
    CHECK(s.getParam(Param::WindQ) == doctest::Approx(3.0f));
}

TEST_CASE("serialize() reproduces the sound after a macro revives a silent layer") {
    std::vector<float> buf(2 * 4800);
    Synth a(48000.0f, 5);
    a.setPreset(Preset::LightRain, 1.0f, 0.0f);
    a.render(buf.data(), 4800);
    a.setPreset(Preset::Snow, 1.0f, 0.0f);          // concrete layer goes silent
    a.render(buf.data(), 4800);
    a.setMacro(Macro::Concrete, 0.8f);              // and comes back via a gain-only macro
    for (int k = 0; k < 20; ++k) a.render(buf.data(), 4800);

    Synth b(48000.0f, 5);
    REQUIRE(b.deserialize(a.serialize().c_str(), 0.0f));
    for (int k = 0; k < 20; ++k) b.render(buf.data(), 4800);
    for (int i = 0; i < kNumParams; ++i) {
        CAPTURE(paramInfo(i).name);
        CHECK(a.getParam((Param)i) == doctest::Approx(b.getParam((Param)i)).epsilon(1e-4));
        CHECK(a.getParam((Param)i) == doctest::Approx(a.paramTarget((Param)i)).epsilon(1e-4));
    }
}
