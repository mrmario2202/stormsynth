// miniaudio_play: play a weather preset on the default audio device, with live keyboard controls.
//
//   miniaudio_play [PresetName]       e.g. miniaudio_play HeavyStorm   (default: LightRain)
//
// Controls (type a key, then press Enter; several keys per line are fine):
//   1..9, 0  presets LightRain ... Dust      c  Clear (fade to silence)
//   + / -    rain intensity up / down        t  thunder now
//   w / s    wind up / down                  m  toggle muffle (indoors)
//   q        quit
//
// The audio callback only calls render(); the control calls below are wait-free and safe from this thread.
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_DECODING
#define MA_NO_GENERATION
#include "third_party/miniaudio.h"

#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

static void audioCallback(ma_device* device, void* output, const void*, ma_uint32 frames) {
    static_cast<storm::Synth*>(device->pUserData)->render(static_cast<float*>(output), frames);
}

static float nudge(storm::Synth& s, storm::Macro m, float delta) {
    const float v = std::clamp(s.macroTarget(m) + delta, 0.0f, 1.0f);
    s.setMacro(m, v);
    return v;
}

int main(int argc, char** argv) {
    storm::Preset preset = storm::Preset::LightRain;
    if (argc > 1 && !storm::presetFromName(argv[1], &preset)) {
        std::fprintf(stderr, "unknown preset '%s'\n", argv[1]);
        return 1;
    }

    storm::Synth synth(48000.0f);

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 2;
    config.sampleRate = 48000;
    config.dataCallback = audioCallback;
    config.pUserData = &synth;

    ma_device device;
    if (ma_device_init(nullptr, &config, &device) != MA_SUCCESS) {
        std::fprintf(stderr, "no audio device available\n");
        return 1;
    }
    // The device may not give us exactly 48 kHz. setSampleRate() resets the synth, so do it before any preset
    // and before the device starts rendering.
    synth.setSampleRate((float)device.sampleRate);
    synth.setPreset(preset, 1.0f, 2.0f);   // fade in over 2 s
    if (ma_device_start(&device) != MA_SUCCESS) {
        std::fprintf(stderr, "cannot start the audio device\n");
        ma_device_uninit(&device);
        return 1;
    }
    std::printf("Playing %s. Keys: 1-9,0 presets, c clear, +/- rain, w/s wind, t thunder, m muffle, q quit\n",
                storm::presetName(preset));

    bool muffled = false;
    float thunderDistance = 0.3f;
    std::string line;
    while (std::getline(std::cin, line)) {
        bool quit = false;
        for (char key : line) {
            switch (key) {
            case 'q': quit = true; break;
            case '+': case '=': std::printf("rain %.1f\n", nudge(synth, storm::Macro::RainIntensity, 0.1f)); break;
            case '-': case '_': std::printf("rain %.1f\n", nudge(synth, storm::Macro::RainIntensity, -0.1f)); break;
            case 'w': std::printf("wind %.1f\n", nudge(synth, storm::Macro::WindSpeed, 0.1f)); break;
            case 's': std::printf("wind %.1f\n", nudge(synth, storm::Macro::WindSpeed, -0.1f)); break;
            case 't':
                thunderDistance = thunderDistance > 0.9f ? 0.1f : thunderDistance + 0.2f;   // close .. far, cycling
                synth.triggerThunder(thunderDistance);
                std::printf("thunder at distance %.1f\n", thunderDistance);
                break;
            case 'm':
                muffled = !muffled;
                synth.setMuffle(muffled ? 0.8f : 0.0f, 0.5f);
                std::printf("muffle %s\n", muffled ? "on" : "off");
                break;
            case 'c': synth.setPreset(storm::Preset::Clear, 1.0f, 3.0f); std::printf("clear\n"); break;
            default:
                if (key >= '0' && key <= '9') {
                    const int index = key == '0' ? 10 : key - '0';   // 1 = LightRain ... 0 = Dust
                    synth.setPreset((storm::Preset)index, 1.0f, 3.0f);
                    std::printf("%s\n", storm::presetName((storm::Preset)index));
                }
            }
        }
        if (quit) break;
    }
    ma_device_uninit(&device);
    return 0;
}
