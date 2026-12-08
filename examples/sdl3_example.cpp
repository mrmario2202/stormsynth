// sdl3_example: play a preset through an SDL3 audio stream (only built when CMake finds SDL3).
//
//   sdl3_example [PresetName] [seconds]      defaults: LightRain, 20 s
//
// SDL3 pulls audio through a stream callback that asks for "additional_amount" bytes; we render exactly that
// many frames (in small pieces) and hand them over with SDL_PutAudioStreamData.
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>

static void SDLCALL streamCallback(void* userdata, SDL_AudioStream* stream, int additionalAmount, int /*totalAmount*/) {
    auto* synth = static_cast<storm::Synth*>(userdata);
    float block[2 * 512];
    int framesNeeded = additionalAmount / (int)(2 * sizeof(float));
    while (framesNeeded > 0) {
        const int n = framesNeeded < 512 ? framesNeeded : 512;
        synth->render(block, (uint32_t)n);
        SDL_PutAudioStreamData(stream, block, n * 2 * (int)sizeof(float));
        framesNeeded -= n;
    }
}

int main(int argc, char** argv) {
    storm::Preset preset = storm::Preset::LightRain;
    if (argc > 1 && !storm::presetFromName(argv[1], &preset)) {
        std::fprintf(stderr, "unknown preset '%s'\n", argv[1]);
        return 1;
    }
    const int seconds = argc > 2 ? std::atoi(argv[2]) : 20;

    if (!SDL_Init(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    storm::Synth synth(48000.0f);
    synth.setPreset(preset, 1.0f, 2.0f);

    SDL_AudioSpec spec;
    SDL_zero(spec);
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = 48000;
    SDL_AudioStream* stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, streamCallback, &synth);
    if (!stream) {
        std::fprintf(stderr, "SDL_OpenAudioDeviceStream: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_ResumeAudioStreamDevice(stream);   // devices opened this way start paused
    std::printf("Playing %s for %d s\n", storm::presetName(preset), seconds);
    SDL_Delay((Uint32)seconds * 1000u);
    SDL_DestroyAudioStream(stream);
    SDL_Quit();
    return 0;
}
