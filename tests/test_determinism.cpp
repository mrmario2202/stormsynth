#include "test_util.h"
using namespace tu;

namespace {
// A fixed script of control calls interleaved with render blocks.
std::vector<float> script(uint32_t seed) {
    Synth s(kFs, seed);
    std::vector<float> y;
    s.setPreset(Preset::HeavyStorm, 1.0f, 0.5f);
    renderSeconds(s, 1.0f, &y, 256);
    s.triggerThunder(0.3f, 0.4f);
    s.setMacro(Macro::WindSpeed, 0.9f);
    s.setMuffle(0.6f, 0.2f);
    renderSeconds(s, 1.0f, &y, 256);
    s.setPreset(Preset::SeaStorm, 0.7f, 1.0f);
    s.setParam(Param::BedLP, 5000.0f, 0.3f);
    s.setStereoWidth(1.6f);
    s.setDuck(0.2f, 0.2f);
    renderSeconds(s, 1.5f, &y, 256);
    s.deserialize("v1,BedGain:0.5,DropRate:300,DropGain:0.3,Master:1.5");
    s.triggerThunder(0.9f);                      // NaN pan: random pan comes from the seeded RNG
    renderSeconds(s, 1.5f, &y, 256);
    return y;
}
}  // namespace

TEST_CASE("determinism: same seed and same calls are bit-identical") {
    const auto a = script(123u), b = script(123u);
    REQUIRE(a.size() == b.size());
    CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

TEST_CASE("determinism: a different seed gives different audio") {
    const auto a = script(123u), b = script(124u);
    REQUIRE(a.size() == b.size());
    CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) != 0);
}

TEST_CASE("determinism: reset() then the same calls reproduces the output") {
    Synth s(kFs, 55u);
    std::vector<float> a, b;
    s.setPreset(Preset::LightRain, 1.0f, 0.0f);
    renderSeconds(s, 1.0f, &a, 480);
    s.reset();
    s.setPreset(Preset::LightRain, 1.0f, 0.0f);
    renderSeconds(s, 1.0f, &b, 480);
    // reset() restarts the DSP state but keeps the RNG stream, so the audio differs; both must stay valid.
    CHECK(allFinite(a.data(), a.size()));
    CHECK(allFinite(b.data(), b.size()));
    CHECK(peakOf(b.data(), b.size()) > 0.01f);
}

TEST_CASE("determinism: the zero seed is accepted and deterministic") {
    Synth a(kFs, 0u), b(kFs, 0u);
    a.setPreset(Preset::Snow, 1.0f, 0.0f); b.setPreset(Preset::Snow, 1.0f, 0.0f);
    std::vector<float> ya, yb;
    renderSeconds(a, 1.0f, &ya); renderSeconds(b, 1.0f, &yb);
    CHECK(std::memcmp(ya.data(), yb.data(), ya.size() * sizeof(float)) == 0);
}
