/* c_api_example: pure C. Renders 5 seconds of HeavyStorm with the C API and writes storm.wav (16-bit stereo).
 *
 * Link this file together with ONE C++ file that contains
 *     #define STORMSYNTH_IMPLEMENTATION
 *     #include "stormsynth.h"
 * (examples/storm_impl.cpp), because the library is header-only C++. stormsynth_c.h must sit next to
 * stormsynth.h so the C API gets compiled in. */
#include "stormsynth_c.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define RATE 48000
#define SECONDS 5

static void put16(FILE* f, unsigned v) { fputc((int)(v & 255), f); fputc((int)((v >> 8) & 255), f); }
static void put32(FILE* f, unsigned long v) { put16(f, (unsigned)(v & 0xFFFF)); put16(f, (unsigned)((v >> 16) & 0xFFFF)); }

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "storm.wav";
    const int frames = RATE * SECONDS;
    float* audio = (float*)malloc(sizeof(float) * 2 * (size_t)frames);
    storm_synth* synth = storm_create((float)RATE, 12345u);
    FILE* f;
    int done = 0, i;

    if (!audio || !synth) { fprintf(stderr, "out of memory\n"); return 1; }

    storm_set_preset(synth, STORM_PRESET_HEAVY_STORM, 1.0f, 0.0f);   /* no fade: start at full strength */
    storm_set_macro(synth, STORM_MACRO_WIND_SPEED, 0.9f);            /* then nudge a macro */
    storm_trigger_thunder(synth, 0.6f, NAN);                         /* NAN pan = random */

    while (done < frames) {                                          /* an audio callback would do this */
        int n = frames - done < 480 ? frames - done : 480;
        storm_render(synth, audio + 2 * done, (unsigned)n);
        done += n;
    }

    f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return 1; }
    fwrite("RIFF", 1, 4, f); put32(f, 36ul + 4ul * (unsigned long)frames);
    fwrite("WAVEfmt ", 1, 8, f); put32(f, 16);
    put16(f, 1); put16(f, 2); put32(f, RATE); put32(f, RATE * 4); put16(f, 4); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, 4ul * (unsigned long)frames);
    for (i = 0; i < 2 * frames; ++i) put16(f, (unsigned)(short)lrintf(audio[i] * 32767.0f));
    fclose(f);

    {
        char settings[512];
        storm_serialize(synth, settings, sizeof settings);
        printf("wrote %s (%d s). settings: %s\n", path, SECONDS, settings);
    }
    storm_destroy(synth);
    free(audio);
    return 0;
}
