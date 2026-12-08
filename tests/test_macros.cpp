#include "test_util.h"
using namespace tu;

namespace {

// Start states: -1 = fresh synth (Clear), otherwise a preset applied instantly and rendered for a moment.
void startState(Synth& s, int state) {
    s.setThunderAuto(false);
    s.setPreset(state < 0 ? Preset::Clear : presetAt(state), 1.0f, 0.0f);
    renderSeconds(s, 0.05f);
}

const char* stateName(int state) { return state < 0 ? "fresh" : storm::presetName(presetAt(state)); }

float expectedAfterSet(Macro m, float x) {
    const auto& mi = storm::macroInfo(m);
    return std::min(std::max(x, mi.min), mi.max);
}

}  // namespace

TEST_CASE("macro contract: setMacro hits its target and leaves every other macro alone") {
    // x as a fraction of the macro's range; values outside [0,1] test clamping.
    const float fractions[] = {0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f, -0.5f, 1.5f};
    for (int state = -1; state < storm::kNumPresets; ++state) {
        Synth s(kFs, 4242u + (uint32_t)(state + 1));
        startState(s, state);
        for (int mi = 0; mi < storm::kNumMacros; ++mi) {
            const Macro m = (Macro)mi;
            for (float f : fractions) {
                const float x = macroAt(m, f);
                float before[storm::kNumMacros];
                for (int k = 0; k < storm::kNumMacros; ++k) before[k] = s.macroTarget((Macro)k);
                s.setMacro(m, x);
                INFO("start " << std::string(stateName(state)) << ", macro " << std::string(storm::macroInfo(m).name) << " set " << x);
                CHECK(std::fabs(s.macroTarget(m) - expectedAfterSet(m, x)) <= 1e-3f);
                for (int k = 0; k < storm::kNumMacros; ++k) {
                    if (k == mi) continue;
                    INFO("other macro " << std::string(storm::macroInfo(k).name) << " was " << before[k]);
                    CHECK(std::fabs(s.macroTarget((Macro)k) - before[k]) <= 1e-4f);
                }
            }
        }
    }
}

TEST_CASE("macro contract: NaN and Inf fall back to the macro default, not a crash") {
    Synth s(kFs);
    for (int mi = 0; mi < storm::kNumMacros; ++mi) {
        const Macro m = (Macro)mi;
        s.setMacro(m, NAN);
        float t = s.macroTarget(m);
        INFO(std::string(storm::macroInfo(m).name));
        CHECK(std::isfinite(t));
        CHECK(t >= storm::macroInfo(m).min - 1e-6f);
        CHECK(t <= storm::macroInfo(m).max + 1e-6f);
        s.setMacro(m, INFINITY);
        t = s.macroTarget(m);
        CHECK(std::isfinite(t));
    }
    s.setMacro((Macro)99, 1.0f);   // out-of-range macro index: ignored
}

TEST_CASE("macro contract: output-stage macros (Muffle, ShelterDetail, StereoWidth, Master)") {
    Synth s(kFs);
    const Macro outs[] = {Macro::Muffle, Macro::ShelterDetail, Macro::StereoWidth, Macro::Master};
    for (Macro m : outs) {
        for (float f : {0.0f, 0.3f, 1.0f, 2.0f, -1.0f}) {
            const float x = macroAt(m, f);
            s.setMacro(m, x);
            INFO(std::string(storm::macroInfo(m).name) << " " << x);
            CHECK(s.macroTarget(m) == doctest::Approx(expectedAfterSet(m, x)).epsilon(1e-6));
        }
    }
    // They are independent of the raw params: serialize lists them, a preset change does not touch them.
    s.setMacro(Macro::Muffle, 0.5f);
    s.setMacro(Macro::StereoWidth, 1.5f);
    s.setMacro(Macro::Master, 0.75f);
    s.setMacro(Macro::ShelterDetail, 1.25f);
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    CHECK(s.macroTarget(Macro::Muffle) == doctest::Approx(0.5f));
    CHECK(s.macroTarget(Macro::StereoWidth) == doctest::Approx(1.5f));
    CHECK(s.macroTarget(Macro::Master) == doctest::Approx(0.75f));
    CHECK(s.macroTarget(Macro::ShelterDetail) == doctest::Approx(1.25f));
    const std::string ser = s.serialize();
    CHECK(ser.find("Muffle:0.5") != std::string::npos);
    CHECK(ser.find("StereoWidth:1.5") != std::string::npos);
    CHECK(ser.find("Master:0.75") != std::string::npos);
}

TEST_CASE("macro(): the live value converges to the target within 0.3 s") {
    const float fractions[] = {0.0f, 0.3f, 0.8f, 1.0f};
    for (int state = -1; state < storm::kNumPresets; ++state) {
        for (int mi = 0; mi < storm::kNumMacros; ++mi) {
            const Macro m = (Macro)mi;
            for (float f : fractions) {
                Synth s(kFs, 99u);
                startState(s, state);
                s.setMacro(m, macroAt(m, f));
                renderSeconds(s, 0.3f);
                INFO("start " << std::string(stateName(state)) << ", macro " << std::string(storm::macroInfo(m).name) << " frac " << f);
                CHECK(std::fabs(s.macro(m) - s.macroTarget(m)) <= 1e-3f);
            }
        }
    }
}

// A morph does not sweep the shape parameters (pitch, Q, gust depth) of a layer that is silent at the end of
// the morph, so for such a layer macro() keeps the old value while macroTarget() reports the preset's value.
// That is by design (no audible difference), so those macros are only compared when their layer is audible.
TEST_CASE("macro(): after a preset morph the live values equal the targets") {
    for (int a = 0; a < storm::kNumPresets; ++a)
        for (int b = 0; b < storm::kNumPresets; ++b) {
            Synth s(kFs, 5u);
            s.setThunderAuto(false);
            s.setPreset(presetAt(a), 1.0f, 0.0f);
            renderSeconds(s, 0.1f);
            s.setPreset(presetAt(b), 0.7f, 0.5f);
            renderSeconds(s, 0.8f);   // morph (0.5 s) is over
            for (int mi = 0; mi < storm::kNumMacros; ++mi) {
                const Macro m = (Macro)mi;
                if (m == Macro::DropSize && s.paramTarget(Param::DropGain) == 0.0f) continue;
                if ((m == Macro::Whistle || m == Macro::Gustiness) && s.paramTarget(Param::WindGain) == 0.0f) continue;
                INFO(std::string(storm::presetName(presetAt(a))) << " -> " << std::string(storm::presetName(presetAt(b)))
                     << ", macro " << std::string(storm::macroInfo(m).name));
                CHECK(std::fabs(s.macro(m) - s.macroTarget(m)) <= 1e-3f);
            }
        }
}

TEST_CASE("named macro wrappers forward to setMacro") {
    Synth s(kFs);
    s.setRainIntensity(0.6f);   CHECK(s.macroTarget(Macro::RainIntensity) == doctest::Approx(0.6f).epsilon(1e-3));
    s.setDropSize(0.2f);        CHECK(s.macroTarget(Macro::DropSize) == doctest::Approx(0.2f).epsilon(1e-3));
    s.setSurfaceMix(0.1f, 0.2f, 0.3f, 0.4f, 0.5f);
    CHECK(s.macroTarget(Macro::Concrete) == doctest::Approx(0.1f).epsilon(1e-3));
    CHECK(s.macroTarget(Macro::Metal) == doctest::Approx(0.5f).epsilon(1e-3));
    s.setWindSpeed(0.7f);       CHECK(s.macroTarget(Macro::WindSpeed) == doctest::Approx(0.7f).epsilon(1e-3));
    s.setGustiness(0.9f);       CHECK(s.macroTarget(Macro::Gustiness) == doctest::Approx(0.9f).epsilon(1e-3));
    s.setWhistle(0.4f);         CHECK(s.macroTarget(Macro::Whistle) == doctest::Approx(0.4f).epsilon(1e-3));
    s.setSandGrit(0.5f);        CHECK(s.macroTarget(Macro::SandGrit) == doctest::Approx(0.5f).epsilon(1e-3));
    s.setSurf(0.5f);            CHECK(s.macroTarget(Macro::Surf) == doctest::Approx(0.5f).epsilon(1e-3));
    s.setThunderRate(4.0f);     CHECK(s.macroTarget(Macro::ThunderRate) == doctest::Approx(4.0f).epsilon(1e-3));
    s.setThunderDistance(0.3f); CHECK(s.macroTarget(Macro::ThunderDistance) == doctest::Approx(0.3f).epsilon(1e-3));
    s.setSnowHush(0.5f);        CHECK(s.macroTarget(Macro::SnowHush) == doctest::Approx(0.5f).epsilon(1e-3));
}
