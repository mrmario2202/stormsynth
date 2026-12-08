/* stormsynth_c.h - C API for stormsynth (for C, Rust, C#, Python ctypes, Godot GDExtension, WebAssembly).
 *
 * The implementation is compiled from stormsynth.h: put both headers in the same folder and, in exactly one
 * C++ file, write
 *     #define STORMSYNTH_IMPLEMENTATION
 *     #include "stormsynth.h"
 * The functions below are then exported with C linkage. The threading contract is the same as the C++ API:
 * every setter is wait-free and may be called from any thread; storm_render() runs on one audio thread.
 *
 * Indices: presets, macros and params use the same order as storm::Preset, storm::Macro and storm::Param.
 * MIT licence. */
#ifndef STORMSYNTH_C_H
#define STORMSYNTH_C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct storm_synth storm_synth;

typedef struct storm_param_info_t {
    const char* name;
    const char* group;
    const char* unit;
    const char* description;
    float min, max, def;
    int curve; /* 0 = linear, 1 = log, 2 = gain (show as dB) */
} storm_param_info_t;

typedef struct storm_macro_info_t {
    const char* name;
    const char* label;
    const char* group;
    const char* unit;
    float min, max, def;
} storm_macro_info_t;

enum {
    STORM_PRESET_CLEAR = 0, STORM_PRESET_LIGHT_RAIN, STORM_PRESET_HEAVY_STORM, STORM_PRESET_SEA_STORM,
    STORM_PRESET_SANDSTORM, STORM_PRESET_FOREST_DRIZZLE, STORM_PRESET_VILLAGE_RAIN, STORM_PRESET_CITY_DRIZZLE,
    STORM_PRESET_SNOW, STORM_PRESET_OVERCAST, STORM_PRESET_DUST
};

enum {
    STORM_MACRO_RAIN_INTENSITY = 0, STORM_MACRO_DROP_SIZE, STORM_MACRO_CONCRETE, STORM_MACRO_LEAVES,
    STORM_MACRO_WOOD, STORM_MACRO_WATER, STORM_MACRO_METAL, STORM_MACRO_WIND_SPEED, STORM_MACRO_GUSTINESS,
    STORM_MACRO_WHISTLE, STORM_MACRO_SAND_GRIT, STORM_MACRO_SURF, STORM_MACRO_THUNDER_RATE,
    STORM_MACRO_THUNDER_DISTANCE, STORM_MACRO_SNOW_HUSH, STORM_MACRO_MUFFLE, STORM_MACRO_SHELTER_DETAIL,
    STORM_MACRO_STEREO_WIDTH, STORM_MACRO_MASTER
};

/* lifecycle (not concurrently with storm_render) */
storm_synth* storm_create(float sampleRate, uint32_t seed);   /* NULL on allocation failure */
void storm_destroy(storm_synth* s);
void storm_set_sample_rate(storm_synth* s, float sampleRate);
void storm_reset(storm_synth* s);
int storm_version(void);                                      /* 10000 * major + 100 * minor + patch */

/* control (any thread, wait-free) */
void storm_set_preset(storm_synth* s, int preset, float intensity, float fadeSeconds);  /* fade < 0: default */
void storm_set_default_fade(storm_synth* s, float seconds);
void storm_set_macro(storm_synth* s, int macro, float value);
float storm_get_macro(const storm_synth* s, int macro);          /* live, follows morphs */
float storm_get_macro_target(const storm_synth* s, int macro);
void storm_set_param(storm_synth* s, int param, float value, float glideSeconds);
float storm_get_param(const storm_synth* s, int param);          /* live */
float storm_get_param_target(const storm_synth* s, int param);
void storm_set_muffle(storm_synth* s, float amount, float seconds);
void storm_set_duck(storm_synth* s, float amount, float seconds);
void storm_set_master_gain(storm_synth* s, float linear);
void storm_set_shelter_detail(storm_synth* s, float linear);              /* 0..2, default 1 */
void storm_set_stereo_width(storm_synth* s, float width);                 /* 0..2, default 1 */
void storm_trigger_thunder(storm_synth* s, float distance01, float pan);   /* pan NAN = random */
void storm_set_thunder_auto(storm_synth* s, int enabled);

/* audio thread */
void storm_render(storm_synth* s, float* interleavedStereo, uint32_t frames);
int storm_idle(const storm_synth* s);
void storm_discard_transient_events(storm_synth* s);                      /* audio thread only */

/* state (control thread; may allocate). storm_serialize returns the full length; writes at most cap-1 chars
 * plus a terminating zero. */
size_t storm_serialize(const storm_synth* s, char* buf, size_t cap);
int storm_deserialize(storm_synth* s, const char* text, float glideSeconds);

/* metadata */
int storm_preset_count(void);
const char* storm_preset_name(int preset);
const char* storm_preset_description(int preset);
int storm_preset_from_name(const char* name);                    /* -1 if unknown */
int storm_param_count(void);
int storm_param_info(int param, storm_param_info_t* out);        /* 0 if out of range */
int storm_macro_count(void);
int storm_macro_info(int macro, storm_macro_info_t* out);

#ifdef __cplusplus
}
#endif

#endif /* STORMSYNTH_C_H */
