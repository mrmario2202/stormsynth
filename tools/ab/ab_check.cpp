// A/B bit-identity check: original NieRWeather wxa::WeatherSynth vs storm::Synth with all new controls at
// their defaults. Build (dev only, needs the original source):
//   zig c++ -target x86_64-windows-gnu -O2 -ffp-contract=off -std=c++17 -Iinclude -I<orig>/src/third_party \
//       tools/ab/ab_check.cpp <orig>/src/third_party/weather_audio.cpp -o ab_check.exe
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"
#include "weather_audio.h"
#include <cstdio>
#include <cstring>
#include <vector>

struct Step { double at; int kind; int a; float x, y; };   // kind 0 preset(a, x=intensity, y=fade) 1 thunder 2 muffle 3 duck 4 detail

static long compare(const char* name, uint32_t seed, const std::vector<Step>& steps, double seconds) {
    wxa::WeatherSynth A(48000.0f, seed);
    storm::Synth B(48000.0f, seed);
    const int blocks[] = {480, 64, 1000, 37, 512, 128};
    std::vector<float> ba(2 * 1000), bb(2 * 1000);
    size_t si = 0; double t = 0; long diff = 0, total = 0; int bi = 0; double maxAbs = 0;
    while (t < seconds) {
        while (si < steps.size() && steps[si].at <= t) {
            const Step& s = steps[si++];
            if (s.kind == 0) { A.setWeather((wxa::Weather)s.a, s.x, s.y); B.setPreset((storm::Preset)s.a, s.x, s.y); }
            if (s.kind == 1) { A.triggerThunder(s.x, s.y); B.triggerThunder(s.x, s.y); }
            if (s.kind == 2) { A.setMuffle(s.x, s.y); B.setMuffle(s.x, s.y); }
            if (s.kind == 3) { A.setDuck(s.x, s.y); B.setDuck(s.x, s.y); }
            if (s.kind == 4) { A.setShelterDetailGain(s.x); B.setShelterDetail(s.x); }
        }
        int n = blocks[bi++ % 6];
        A.render(ba.data(), n); B.render(bb.data(), n);
        for (int i = 0; i < 2 * n; ++i) {
            if (std::memcmp(&ba[i], &bb[i], 4)) { ++diff; double d = std::fabs(ba[i] - bb[i]); if (d > maxAbs) maxAbs = d; }
            ++total;
        }
        t += n / 48000.0;
    }
    std::printf("%-22s %s  (%ld/%ld samples differ, max %.3g)\n", name, diff ? "DIFF" : "identical", diff, total, maxAbs);
    return diff;
}

int main() {
    long bad = 0;
    for (int w = 1; w <= 10; ++w) {
        std::vector<Step> st = {{0, 0, w, 1.0f, 0.0f}, {5, 1, 0, 0.3f, -0.5f}, {14, 1, 0, 0.9f, NAN}};
        bad += compare(storm::presetName((storm::Preset)w), 1000u + w * 7919u, st, 75.0);
    }
    bad += compare("morph chain", 42, {{0, 0, 1, 0.8f, 3}, {6, 0, 2, 1, 10}, {20, 0, 8, 1, 5}, {30, 0, 3, 0.6f, 4}, {38, 0, 0, 0, 3}}, 45);
    bad += compare("intensity 0.35", 7, {{0, 0, 6, 0.35f, 0}}, 20);
    bad += compare("muffle + detail", 9, {{0, 0, 6, 1, 0}, {2, 2, 0, 0.8f, 1}, {6, 4, 0, 1.7f, 0}, {12, 2, 0, 0, 0.5f}}, 18);
    bad += compare("duck", 11, {{0, 0, 2, 1, 0}, {3, 3, 0, 1, 0.15f}, {6, 3, 0, 0, 0.5f}, {9, 3, 0, 0.4f, 0.8f}}, 14);
    std::printf(bad ? "\nFAIL\n" : "\nALL IDENTICAL\n");
    return bad ? 1 : 0;
}
