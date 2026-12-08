#include "test_util.h"
using namespace tu;

TEST_CASE("paramInfo: defaults lie within ranges, metadata is sane") {
    for (int i = 0; i < storm::kNumParams; ++i) {
        const auto& pi = storm::paramInfo(i);
        INFO("param " << i << " " << std::string(pi.name));
        CHECK(pi.name != nullptr);
        CHECK(std::strlen(pi.name) > 0);
        CHECK(pi.min < pi.max);
        CHECK(pi.def >= pi.min);
        CHECK(pi.def <= pi.max);
        Param back = Param::BedGain;
        CHECK(storm::paramFromName(pi.name, &back));
        CHECK((int)back == i);
    }
    CHECK(std::strcmp(storm::paramInfo(-1).name, "?") == 0);
    CHECK(std::strcmp(storm::paramInfo(storm::kNumParams).name, "?") == 0);
}

TEST_CASE("macroInfo: defaults lie within ranges, names round-trip") {
    for (int i = 0; i < storm::kNumMacros; ++i) {
        const auto& mi = storm::macroInfo(i);
        INFO("macro " << std::string(mi.name));
        CHECK(mi.min < mi.max);
        CHECK(mi.def >= mi.min);
        CHECK(mi.def <= mi.max);
        Macro back = Macro::RainIntensity;
        CHECK(storm::macroFromName(mi.name, &back));
        CHECK((int)back == i);
    }
}

TEST_CASE("preset names round-trip and accept alternative spellings") {
    for (int i = 0; i < storm::kNumPresets; ++i) {
        Preset p = Preset::Clear;
        CHECK(storm::presetFromName(storm::presetName(presetAt(i)), &p));
        CHECK((int)p == i);
        CHECK(std::strlen(storm::presetDescription(presetAt(i))) > 0);
    }
    Preset p = Preset::Clear;
    CHECK(storm::presetFromName("heavy_storm", &p)); CHECK(p == Preset::HeavyStorm);
    CHECK(storm::presetFromName("HEAVY-STORM", &p)); CHECK(p == Preset::HeavyStorm);
    CHECK(storm::presetFromName("sea storm", &p));   CHECK(p == Preset::SeaStorm);
    CHECK_FALSE(storm::presetFromName("Hurricane", &p));
    CHECK_FALSE(storm::presetFromName(nullptr, &p));
}

TEST_CASE("setParam clamps to the declared range, NaN/Inf fall back to the default") {
    Synth s(kFs);
    for (int i = 0; i < storm::kNumParams; ++i) {
        const auto& pi = storm::paramInfo(i);
        const Param p = (Param)i;
        INFO("param " << std::string(pi.name));
        s.setParam(p, pi.min - 1000.0f);  CHECK(s.paramTarget(p) == pi.min);
        s.setParam(p, pi.max + 1000.0f);  CHECK(s.paramTarget(p) == pi.max);
        s.setParam(p, -1e30f);            CHECK(s.paramTarget(p) == pi.min);
        s.setParam(p, 1e30f);             CHECK(s.paramTarget(p) == pi.max);
        const float mid = 0.5f * (pi.min + pi.max);
        s.setParam(p, mid);               CHECK(s.paramTarget(p) == mid);
        s.setParam(p, NAN);               CHECK(s.paramTarget(p) == pi.def);
        s.setParam(p, mid);
        s.setParam(p, INFINITY);          CHECK(s.paramTarget(p) == pi.def);
        s.setParam(p, mid);
        s.setParam(p, -INFINITY);         CHECK(s.paramTarget(p) == pi.def);
    }
}

TEST_CASE("setParam ignores an out-of-range parameter index") {
    Synth s(kFs);
    s.setParam((Param)200, 1.0f);
    CHECK(s.getParam((Param)200) == 0.0f);
    CHECK(s.paramTarget((Param)200) == 0.0f);
    CHECK(s.serialize() == "v1");
}

TEST_CASE("presetParams stays inside every parameter range") {
    const float intensities[] = {0.0f, 0.5f, 1.0f, -3.0f, 7.0f, NAN};
    float p[storm::kNumParams];
    for (int pi = 0; pi < storm::kNumPresets; ++pi)
        for (float in : intensities) {
            Synth::presetParams(presetAt(pi), in, p);
            for (int i = 0; i < storm::kNumParams; ++i) {
                const auto& info = storm::paramInfo(i);
                INFO(std::string(storm::presetName(presetAt(pi))) << " intensity " << in << " param " << std::string(info.name) << " = " << p[i]);
                CHECK(std::isfinite(p[i]));
                CHECK(p[i] >= info.min);
                CHECK(p[i] <= info.max);
            }
        }
}

TEST_CASE("Clear preset equals the parameter defaults") {
    float p[storm::kNumParams];
    Synth::presetParams(Preset::Clear, 1.0f, p);
    for (int i = 0; i < storm::kNumParams; ++i) {
        INFO(std::string(storm::paramInfo(i).name));
        CHECK(p[i] == storm::paramInfo(i).def);
    }
}

TEST_CASE("fresh synth: targets equal defaults, serialize is the bare version tag") {
    Synth s(kFs);
    CHECK(s.serialize() == "v1");
    for (int i = 0; i < storm::kNumParams; ++i) CHECK(s.paramTarget((Param)i) == storm::paramInfo(i).def);
}

TEST_CASE("fresh synth: macroTarget equals macroInfo default") {
    Synth s(kFs);
    for (int i = 0; i < storm::kNumMacros; ++i) {
        INFO(std::string(storm::macroInfo(i).name));
        CHECK(s.macroTarget((Macro)i) == doctest::Approx(storm::macroInfo(i).def).epsilon(1e-3));
    }
}

TEST_CASE("output stage setters clamp") {
    Synth s(kFs);
    s.setMasterGain(100.0f);   CHECK(s.macroTarget(Macro::Master) == 4.0f);   // direct setter allows up to 4
    s.setMacro(Macro::Master, 100.0f);          CHECK(s.macroTarget(Macro::Master) == 2.0f);
    s.setMacro(Macro::Master, -1.0f);           CHECK(s.macroTarget(Macro::Master) == 0.0f);
    s.setMacro(Macro::StereoWidth, 9.0f);       CHECK(s.macroTarget(Macro::StereoWidth) == 2.0f);
    s.setMacro(Macro::ShelterDetail, 9.0f);     CHECK(s.macroTarget(Macro::ShelterDetail) == 2.0f);
    s.setMacro(Macro::Muffle, 9.0f);            CHECK(s.macroTarget(Macro::Muffle) == 1.0f);
    s.setMuffle(NAN);                           CHECK(s.macroTarget(Macro::Muffle) == 0.0f);
    s.setStereoWidth(NAN);                      CHECK(s.macroTarget(Macro::StereoWidth) == 1.0f);
    s.setShelterDetail(NAN);                    CHECK(s.macroTarget(Macro::ShelterDetail) == 1.0f);
}
