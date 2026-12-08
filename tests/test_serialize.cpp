#include "test_util.h"
#include <clocale>
#include <string>
using namespace tu;

namespace {
struct Rnd {
    uint64_t s;
    uint32_t u32() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
    float uni() { return (float)(u32() & 0xFFFFFF) / 16777216.0f; }
};

struct Snapshot {
    uint32_t params[storm::kNumParams];
    uint32_t macros[storm::kNumMacros];
    std::string text;
    bool operator==(const Snapshot& o) const {
        return text == o.text && std::memcmp(params, o.params, sizeof params) == 0 &&
               std::memcmp(macros, o.macros, sizeof macros) == 0;
    }
};
Snapshot snap(const Synth& s) {
    Snapshot r;
    for (int i = 0; i < storm::kNumParams; ++i) r.params[i] = bitsOf(s.paramTarget((Param)i));
    for (int i = 0; i < storm::kNumMacros; ++i) r.macros[i] = bitsOf(s.macroTarget((Macro)i));
    r.text = s.serialize();
    return r;
}
}  // namespace

TEST_CASE("serialize: random parameter sets round-trip exactly") {
    Rnd r{0x9E3779B97F4A7C15ULL};
    for (int iter = 0; iter < 300; ++iter) {
        Synth a(kFs, 1u);
        for (int i = 0; i < storm::kNumParams; ++i) {
            if (r.u32() % 3 == 0) continue;   // leave some at the default
            const auto& pi = storm::paramInfo(i);
            float v = pi.min + (pi.max - pi.min) * r.uni();
            if (pi.curve == storm::Curve::Log && r.u32() % 2) v = pi.min * std::pow(pi.max / pi.min, r.uni());
            a.setParam((Param)i, v);
        }
        if (r.u32() % 2) a.setMuffle(r.uni(), 0.1f);
        if (r.u32() % 2) a.setShelterDetail(r.uni() * 2.0f);
        if (r.u32() % 2) a.setStereoWidth(r.uni() * 2.0f);
        if (r.u32() % 2) a.setMasterGain(r.uni() * 4.0f);
        const std::string text = a.serialize();
        Synth b(kFs, 2u);
        b.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);   // deserialize must reset everything not listed
        b.setMuffle(0.9f);
        REQUIRE(b.deserialize(text.c_str(), 0.0f));
        INFO(text);
        CHECK(snap(a) == snap(b));
        CHECK(b.serialize() == text);
    }
}

TEST_CASE("serialize: only non-default values are listed, in a stable, URL-safe alphabet") {
    Synth s(kFs);
    CHECK(s.serialize() == "v1");
    s.setParam(Param::DropRate, 420.0f);
    s.setMuffle(0.5f);
    CHECK(s.serialize() == "v1,DropRate:420,Muffle:0.5");
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.0f);
    const std::string t = s.serialize();
    CHECK(t.rfind("v1,", 0) == 0);
    for (char c : t) CHECK(((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           c == ',' || c == ':' || c == '.' || c == '+' || c == '-'));
}

TEST_CASE("serialize: every preset at several intensities round-trips") {
    for (int pi = 0; pi < storm::kNumPresets; ++pi)
        for (float in : {0.0f, 0.3f, 0.5f, 1.0f}) {
            Synth a(kFs), b(kFs);
            a.setPreset(presetAt(pi), in, 0.0f);
            REQUIRE(b.deserialize(a.serialize().c_str(), 0.0f));
            INFO(std::string(storm::presetName(presetAt(pi))) << " " << in);
            CHECK(snap(a) == snap(b));
        }
}

TEST_CASE("deserialize: preset-link form p=Name&i=x") {
    Synth s(kFs);
    REQUIRE(s.deserialize("p=HeavyStorm&i=0.8", 0.0f));
    float want[storm::kNumParams];
    Synth::presetParams(Preset::HeavyStorm, (float)std::lrint(0.8f * 65535.0f) * (1.0f / 65535.0f), want);
    for (int i = 0; i < storm::kNumParams; ++i) {
        INFO(std::string(storm::paramInfo(i).name));
        CHECK(s.paramTarget((Param)i) == doctest::Approx(want[i]).epsilon(1e-5));
    }
    REQUIRE(s.deserialize("p=heavy_storm", 0.0f));
    Synth::presetParams(Preset::HeavyStorm, 1.0f, want);
    CHECK(s.paramTarget(Param::BedGain) == doctest::Approx(want[(int)Param::BedGain]).epsilon(1e-5));
    REQUIRE(s.deserialize("#p=Snow&i=0.5", 0.0f));   // a leading '#' (URL hash) is skipped
    Synth::presetParams(Preset::Snow, 0.5f, want);
    CHECK(s.paramTarget(Param::HollowGain) == doctest::Approx(want[(int)Param::HollowGain]).epsilon(1e-4));
    REQUIRE(s.deserialize("p=Clear", 0.0f));
    CHECK(s.paramTarget(Param::BedGain) == 0.0f);
}

TEST_CASE("deserialize: out-of-range values clamp, unknown keys are ignored") {
    Synth s(kFs);
    REQUIRE(s.deserialize("v1,BedGain:99,WindFreq:-5,FutureKnob:3", 0.0f));
    CHECK(s.paramTarget(Param::BedGain) == storm::paramInfo(Param::BedGain).max);
    CHECK(s.paramTarget(Param::WindFreq) == storm::paramInfo(Param::WindFreq).min);
}

TEST_CASE("deserialize: malformed input returns false and changes nothing") {
    const char* bad[] = {
        "", "garbage", "v2", "v1x", "V1", "v1,", "v1,,", "v1,BedGain", "v1,BedGain:", "v1,BedGain:abc",
        "v1,BedGain:nan", "v1,BedGain:inf", "v1,BedGain:1;", "v1,:1", "v1,BedGain:1,", "v1,BedGain:1,WindGain",
        "v1,BedGain:1,WindGain:x", "v1 BedGain:1", "p=", "p=Nope", "p=HeavyStorm&i=", "p=HeavyStorm&i=abc",
        "p=HeavyStorm&i=0.5x", "v1,BedGain:1e999", "v1,BedGain:1:2",
        "v1,AVeryLongKeyNameThatDefinitelyDoesNotFitInTheBuffer:1", "p=AVeryLongPresetNameThatDoesNotFit",
    };
    Synth s(kFs);
    s.setPreset(Preset::SeaStorm, 0.7f, 0.0f);
    s.setMuffle(0.3f);
    s.setMasterGain(1.5f);
    const Snapshot before = snap(s);
    for (const char* t : bad) {
        INFO("input: \"" << t << "\"");
        CHECK_FALSE(s.deserialize(t, 0.0f));
        CHECK(snap(s) == before);
    }
    CHECK_FALSE(s.deserialize(nullptr, 0.0f));
    CHECK(snap(s) == before);
}

TEST_CASE("serialize: locale robustness (comma-decimal locale)") {
    const char* candidates[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8", "fr_FR",
                                "German", "German_Germany", "French", "French_France", "pt_BR.UTF-8", "ru_RU.UTF-8"};
    const std::string old = std::setlocale(LC_ALL, nullptr) ? std::setlocale(LC_ALL, nullptr) : "C";
    const char* chosen = nullptr;
    for (const char* c : candidates) {
        if (std::setlocale(LC_NUMERIC, c) && std::localeconv()->decimal_point[0] == ',') { chosen = c; break; }
    }
    if (!chosen) {
        std::setlocale(LC_ALL, old.c_str());
        MESSAGE("no comma-decimal locale installed on this machine: locale test skipped");
        return;
    }
    MESSAGE("using locale " << std::string(chosen));
    Synth a(kFs), b(kFs);
    a.setParam(Param::BedGain, 0.707945764f);
    a.setParam(Param::DropRate, 123.456f);
    a.setMuffle(0.25f);
    const std::string t = a.serialize();
    CHECK(t.find(',') != std::string::npos);
    CHECK(t.find("BedGain:0.707945764") != std::string::npos);   // '.' in the text whatever the locale
    REQUIRE(b.deserialize(t.c_str(), 0.0f));
    CHECK(snap(a) == snap(b));
    REQUIRE(b.deserialize("p=Snow&i=0.5", 0.0f));
    std::setlocale(LC_ALL, old.c_str());
}
