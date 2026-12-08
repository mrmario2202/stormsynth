/* Smoke test for the C API (compiled as C). The implementation lives in tests/impl.cpp. */
#include "stormsynth_c.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++failures; } \
    } while (0)

int main(void) {
    CHECK(storm_version() == 10000);
    CHECK(storm_preset_count() == 11);
    CHECK(storm_param_count() == 38);
    CHECK(storm_macro_count() == 19);
    CHECK(strcmp(storm_preset_name(STORM_PRESET_HEAVY_STORM), "HeavyStorm") == 0);
    CHECK(storm_preset_from_name("sea_storm") == STORM_PRESET_SEA_STORM);
    CHECK(storm_preset_from_name("nope") == -1);
    CHECK(strlen(storm_preset_description(STORM_PRESET_SNOW)) > 0);

    storm_param_info_t pi;
    CHECK(storm_param_info(0, &pi) == 1);
    CHECK(strcmp(pi.name, "BedGain") == 0);
    CHECK(pi.min < pi.max && pi.def >= pi.min && pi.def <= pi.max);
    CHECK(pi.curve == 2);
    CHECK(storm_param_info(-1, &pi) == 0);
    CHECK(storm_param_info(38, &pi) == 0);
    CHECK(storm_param_info(0, NULL) == 0);

    storm_macro_info_t mi;
    CHECK(storm_macro_info(STORM_MACRO_MASTER, &mi) == 1);
    CHECK(strcmp(mi.name, "Master") == 0);
    CHECK(storm_macro_info(19, &mi) == 0);

    storm_synth* s = storm_create(48000.0f, 1234u);
    CHECK(s != NULL);
    if (!s) return 1;
    CHECK(storm_idle(s) == 1);

    storm_set_thunder_auto(s, 0);
    storm_set_preset(s, STORM_PRESET_HEAVY_STORM, 1.0f, 0.0f);
    storm_set_macro(s, STORM_MACRO_WIND_SPEED, 0.8f);
    CHECK(fabsf(storm_get_macro_target(s, STORM_MACRO_WIND_SPEED) - 0.8f) < 1e-3f);
    storm_set_param(s, 1 /* BedHP */, 400.0f, 0.0f);
    CHECK(fabsf(storm_get_param_target(s, 1) - 400.0f) < 1e-3f);
    storm_set_muffle(s, 0.2f, 0.1f);
    storm_set_duck(s, 0.0f, 0.1f);
    storm_set_master_gain(s, 1.0f);
    storm_trigger_thunder(s, 0.4f, NAN);

    {
        static float buf[2 * 480];
        float peak = 0.0f;
        int block, i, finite = 1;
        for (block = 0; block < 200; ++block) {
            storm_render(s, buf, 480);
            for (i = 0; i < 960; ++i) {
                if (!isfinite(buf[i])) finite = 0;
                if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
            }
        }
        CHECK(finite);
        CHECK(peak > 0.01f);
        CHECK(peak <= 0.9700001f);
        CHECK(storm_idle(s) == 0);
        CHECK(fabsf(storm_get_macro(s, STORM_MACRO_WIND_SPEED) - 0.8f) < 1e-3f);
        CHECK(fabsf(storm_get_param(s, 1) - 400.0f) < 1.0f);
    }

    {
        char small[8];
        char big[1024];
        size_t full = storm_serialize(s, NULL, 0);
        size_t n = storm_serialize(s, big, sizeof big);
        CHECK(full == n);
        CHECK(n > 2 && n < sizeof big);
        CHECK(strncmp(big, "v1", 2) == 0);
        CHECK(storm_serialize(s, small, sizeof small) == full);   /* truncated copy, full length returned */
        CHECK(strlen(small) == sizeof small - 1);

        storm_synth* t = storm_create(48000.0f, 99u);
        CHECK(t != NULL);
        CHECK(storm_deserialize(t, big, 0.0f) == 1);
        {
            char again[1024];
            storm_serialize(t, again, sizeof again);
            CHECK(strcmp(big, again) == 0);
        }
        CHECK(storm_deserialize(t, "garbage", 0.0f) == 0);
        CHECK(storm_deserialize(t, "p=Snow&i=0.5", 0.0f) == 1);
        storm_set_sample_rate(t, 44100.0f);
        storm_reset(t);
        storm_destroy(t);
    }

    storm_set_preset(s, STORM_PRESET_CLEAR, 1.0f, 0.5f);
    {
        static float buf[2 * 4800];
        int k;
        for (k = 0; k < 40 * 10; ++k) storm_render(s, buf, 4800);   /* 40 s: fade + thunder tail */
        CHECK(storm_idle(s) == 1);
    }

    storm_render(NULL, NULL, 0);          /* NULL-safe */
    storm_set_macro(NULL, 0, 0.0f);
    CHECK(storm_idle(NULL) == 1);
    storm_destroy(s);
    storm_destroy(NULL);

    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    printf("c api ok\n");
    return 0;
}
