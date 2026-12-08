// offline_render: render weather to WAV files without an audio device.
//
//   offline_render <outdir> [seconds]            one WAV per preset (Clear is skipped), 60 s each by default
//   offline_render <outdir> --preset HeavyStorm  just that preset
//   offline_render <outdir> --settings "v1,BedGain:0.7,DropRate:300"   one WAV from a serialize() string
//   options: --pcm16 (16-bit PCM instead of 32-bit float)
//            --seeds K       also render seeds k = 1..K-1; the extra files are named <Preset>.s<k>.wav
//            --seed-index k  render only seed k (default 0), written as <Preset>.wav
// Seed k of preset p is 1000 + 7919 * p + 104729 * k, so k = 0 is the single-seed render humans listen to.
// tools/analyze.py averages the loudness of K seeds (energy mean) to get a figure with a small seed-to-seed SD.
//
// This is also the "canonical analysis render" that tools/analyze.py and the loudness check use, so it must stay
// deterministic: 48 kHz, Synth(48000, 1000 + 7919 * presetIndex), automatic thunder off, preset at intensity 1
// with no fade, 4 s warm-up (discarded), then the measured section in fixed blocks of 480 frames.
// HeavyStorm and SeaStorm get three scripted thunder rolls inside the measured section (3 s, 23 s and 43 s in)
// so the loudness figure always contains thunder.
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kSampleRate = 48000;
constexpr uint32_t kBlock = 480;
constexpr float kWarmupSeconds = 4.0f;

struct Thunder { float atSeconds, distance, pan; };
const Thunder kStormThunder[] = {{3.0f, 0.8f, -0.4f}, {23.0f, 0.95f, 0.5f}, {43.0f, 0.85f, 0.0f}};

void put16(FILE* f, uint16_t v) { fputc(v & 255, f); fputc(v >> 8, f); }
void put32(FILE* f, uint32_t v) { put16(f, (uint16_t)(v & 0xFFFF)); put16(f, (uint16_t)(v >> 16)); }

// Minimal RIFF/WAVE writer: stereo, 48 kHz, 16-bit PCM or 32-bit float.
bool writeWav(const std::string& path, const std::vector<float>& stereo, bool pcm16) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const uint32_t bytesPer = pcm16 ? 2 : 4;
    const uint32_t dataBytes = (uint32_t)stereo.size() * bytesPer;
    std::fwrite("RIFF", 1, 4, f); put32(f, 36 + dataBytes);
    std::fwrite("WAVEfmt ", 1, 8, f); put32(f, 16);
    put16(f, pcm16 ? 1 : 3);               // 1 = PCM, 3 = IEEE float
    put16(f, 2); put32(f, kSampleRate); put32(f, kSampleRate * 2 * bytesPer);
    put16(f, (uint16_t)(2 * bytesPer)); put16(f, (uint16_t)(8 * bytesPer));
    std::fwrite("data", 1, 4, f); put32(f, dataBytes);
    if (pcm16) {
        for (float s : stereo) {
            float c = s > 1.0f ? 1.0f : (s < -1.0f ? -1.0f : s);
            put16(f, (uint16_t)(int16_t)std::lrint(c * 32767.0f));
        }
    } else {
        std::fwrite(stereo.data(), sizeof(float), stereo.size(), f);   // little-endian hosts only (x86, ARM)
    }
    return std::fclose(f) == 0;
}

// Renders the canonical analysis signal. `setup` configures the synth after the (thunder-off) construction.
template <class Setup>
std::vector<float> renderCanonical(uint32_t seed, float seconds, bool stormThunder, Setup setup) {
    storm::Synth synth((float)kSampleRate, seed);
    synth.setThunderAuto(false);
    setup(synth);
    std::vector<float> block(2 * kBlock);
    const uint32_t warmBlocks = (uint32_t)(kWarmupSeconds * kSampleRate) / kBlock;
    for (uint32_t b = 0; b < warmBlocks; ++b) synth.render(block.data(), kBlock);

    const uint32_t blocks = (uint32_t)(seconds * kSampleRate) / kBlock;
    std::vector<float> out;
    out.reserve((size_t)blocks * kBlock * 2);
    size_t nextThunder = 0;
    for (uint32_t b = 0; b < blocks; ++b) {
        const float t = (float)(b * kBlock) / (float)kSampleRate;
        if (stormThunder && nextThunder < sizeof kStormThunder / sizeof kStormThunder[0] &&
            t >= kStormThunder[nextThunder].atSeconds) {
            synth.triggerThunder(kStormThunder[nextThunder].distance, kStormThunder[nextThunder].pan);
            ++nextThunder;
        }
        synth.render(block.data(), kBlock);
        out.insert(out.end(), block.begin(), block.end());
    }
    return out;
}

std::vector<float> renderPreset(storm::Preset p, float seconds, uint32_t k = 0) {
    const uint32_t seed = 1000u + 7919u * (uint32_t)p + 104729u * k;
    const bool isStorm = p == storm::Preset::HeavyStorm || p == storm::Preset::SeaStorm;
    return renderCanonical(seed, seconds, isStorm, [&](storm::Synth& s) { s.setPreset(p, 1.0f, 0.0f); });
}

void usage() {
    std::fprintf(stderr,
                 "usage: offline_render <outdir> [seconds] [--preset Name] [--settings \"v1,...\"] [--pcm16]\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::string outdir, presetArg, settings;
    float seconds = 60.0f;
    bool pcm16 = false;
    int seeds = 1;
    uint32_t seedIndex = 0;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--pcm16")) pcm16 = true;
        else if (!std::strcmp(argv[i], "--seeds") && i + 1 < argc) seeds = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--seed-index") && i + 1 < argc) seedIndex = (uint32_t)std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--preset") && i + 1 < argc) presetArg = argv[++i];
        else if (!std::strcmp(argv[i], "--settings") && i + 1 < argc) settings = argv[++i];
        else if (argv[i][0] != '-' && outdir.empty()) outdir = argv[i];
        else if (argv[i][0] != '-' && std::atof(argv[i]) > 0.0) seconds = (float)std::atof(argv[i]);
        else { usage(); return 2; }
    }
    if (outdir.empty()) { usage(); return 2; }
    std::error_code ec;
    std::filesystem::create_directories(outdir, ec);

    auto save = [&](const std::string& name, const std::vector<float>& audio) {
        const std::string path = (std::filesystem::path(outdir) / (name + ".wav")).string();
        if (!writeWav(path, audio, pcm16)) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return false; }
        std::printf("wrote %s (%.1f s)\n", path.c_str(), (double)audio.size() / 2.0 / kSampleRate);
        return true;
    };

    if (!settings.empty()) {
        bool ok = true;
        auto audio = renderCanonical(1000u, seconds, false, [&](storm::Synth& s) { ok = s.deserialize(settings.c_str(), 0.0f); });
        if (!ok) { std::fprintf(stderr, "malformed settings string\n"); return 1; }
        return save("custom", audio) ? 0 : 1;
    }
    if (!presetArg.empty()) {
        storm::Preset p;
        if (!storm::presetFromName(presetArg.c_str(), &p)) { std::fprintf(stderr, "unknown preset '%s'\n", presetArg.c_str()); return 1; }
        return save(storm::presetName(p), renderPreset(p, seconds, seedIndex)) ? 0 : 1;
    }
    for (int i = 1; i < storm::kNumPresets; ++i) {      // skip Clear (silence)
        const storm::Preset p = (storm::Preset)i;
        for (int k = 0; k < (seeds > 0 ? seeds : 1); ++k) {
            const std::string name = std::string(storm::presetName(p)) + (k ? ".s" + std::to_string(k) : "");
            if (!save(name, renderPreset(p, seconds, seedIndex + (uint32_t)k))) return 1;
        }
    }
    return 0;
}
