// bench: CPU cost of stormsynth per second of audio, printed as a markdown table.
//
//   bench [seconds=60] [repetitions=3]
//
// For each preset (intensity 1, automatic thunder on): 4 s warm-up, then `seconds` of audio rendered in blocks
// of 256 frames at 48 kHz on this thread; the fastest repetition is reported. "% of one core" is the share of a
// single core needed to render in real time. The last row is a stress case: HeavyStorm with all five impact
// surfaces at 1, muffle 0.5 and stereo width 1.5.
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

constexpr uint32_t kRate = 48000;
constexpr uint32_t kBlock = 256;

template <class Setup>
double msPerAudioSecond(Setup setup, double seconds, int reps, double* checksum) {
    double best = 1e30;
    std::vector<float> buf(2 * kBlock);
    for (int r = 0; r < reps; ++r) {
        storm::Synth synth((float)kRate, 4242u);
        setup(synth);
        const uint32_t warm = 4 * kRate / kBlock;
        for (uint32_t b = 0; b < warm; ++b) synth.render(buf.data(), kBlock);
        const uint32_t blocks = (uint32_t)(seconds * kRate) / kBlock;
        double sum = 0.0;
        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t b = 0; b < blocks; ++b) {
            synth.render(buf.data(), kBlock);
            sum += buf[0] + buf[kBlock];     // keep the optimiser honest
        }
        const auto t1 = std::chrono::steady_clock::now();
        *checksum += sum;
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const double audioSeconds = (double)blocks * kBlock / kRate;
        if (ms / audioSeconds < best) best = ms / audioSeconds;
    }
    return best;
}

}  // namespace

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 60.0;
    const int reps = argc > 2 ? std::atoi(argv[2]) : 3;
    double checksum = 0.0;

    std::printf("| Preset | ms per second of audio | %% of one core | x real time |\n");
    std::printf("|---|---:|---:|---:|\n");
    auto row = [&](const char* name, double ms) {
        std::printf("| %s | %.3f | %.2f%% | %.0fx |\n", name, ms, ms / 10.0, 1000.0 / ms);
    };
    for (int i = 1; i < storm::kNumPresets; ++i) {       // Clear costs nothing by design
        const storm::Preset p = (storm::Preset)i;
        row(storm::presetName(p),
            msPerAudioSecond([&](storm::Synth& s) { s.setPreset(p, 1.0f, 0.0f); }, seconds, reps, &checksum));
    }
    row("stress: HeavyStorm + all surfaces 1 + muffle 0.5 + width 1.5",
        msPerAudioSecond(
            [](storm::Synth& s) {
                s.setPreset(storm::Preset::HeavyStorm, 1.0f, 0.0f);
                for (storm::Macro m : {storm::Macro::Concrete, storm::Macro::Leaves, storm::Macro::Wood,
                                       storm::Macro::Water, storm::Macro::Metal})
                    s.setMacro(m, 1.0f);
                s.setMuffle(0.5f, 0.01f);
                s.setStereoWidth(1.5f);
            },
            seconds, reps, &checksum));
    std::fprintf(stderr, "(%.0f s per preset, best of %d, checksum %g)\n", seconds, reps, checksum);
    return 0;
}
