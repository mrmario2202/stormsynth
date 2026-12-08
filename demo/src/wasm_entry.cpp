// Entry point for the browser demo: compiles stormsynth (C++ library + C API) to a standalone WebAssembly
// module with no JS glue. The functions below are demo-only helpers that give JS fixed buffers in linear
// memory, so nothing has to be allocated per audio block.
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"   // also pulls in stormsynth_c.h (side by side) and compiles the storm_* C API

namespace {
constexpr uint32_t kAudioFrames = 4096;   // the offline WAV worker renders in chunks of this size
float g_audio[2 * kAudioFrames];          // interleaved stereo render buffer
char g_text[4096];                        // scratch for strings (serialize / deserialize / metadata structs)
}  // namespace

extern "C" {
float* storm_demo_audio(void) { return g_audio; }
uint32_t storm_demo_audio_frames(void) { return kAudioFrames; }
char* storm_demo_text(void) { return g_text; }
uint32_t storm_demo_text_capacity(void) { return (uint32_t)sizeof g_text; }
}
