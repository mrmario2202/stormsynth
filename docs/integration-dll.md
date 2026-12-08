# DLL and Game-Mod Integration Guide

This guide covers embedding `stormsynth` in a DLL plugin, ASI/SKSE/BepInEx mod, or custom game engine hook.

## 1. Lifetime and thread ownership

Create `storm::Synth` once the audio device sample rate is known (for example, when initializing your audio hook or opening your output stream), and destroy it only after the audio callback is unhooked or the device is stopped.

```cpp
// Header / module state
std::unique_ptr<storm::Synth> g_synth;

void onAudioDeviceReady(float sampleRate) {
    g_synth = std::make_unique<storm::Synth>(sampleRate);
    g_synth->setPreset(storm::Preset::Clear, 0.0f, 0.0f);
}

void onShutdown() {
    // Unhook audio callback or stop ma_device BEFORE resetting g_synth
    stopAudioHookOrDevice();
    g_synth.reset();
}
```

### Which thread calls what

| Thread | Allowed calls |
| :--- | :--- |
| **Game / update / UI thread** | `setPreset`, `setDefaultFade`, `setMacro`, named macro wrappers, `setParam`, `setMuffle`, `setShelterDetail`, `setStereoWidth`, `setMasterGain`, `setDuck`, `triggerThunder`, `setThunderAuto`, `macro`, `macroTarget`, `getParam`, `paramTarget`, `serialize`, `deserialize`, `idle` |
| **Audio callback thread** | `render`, `idle`, `discardTransientEvents` |
| **Stopped / synchronized setup only** | Constructor, destructor, `setSampleRate`, `reset` |

For the formal lock-free guarantees, see [docs/realtime.md](realtime.md).

## 2. Hooking an existing audio callback vs. opening your own device

### Option A: Hooking an existing game mixer (additive mix)

If you hook a game's stereo `float` render callback (e.g. XAudio2, WASAPI, FMOD, or a custom engine mixer), render into a small stack buffer and add it into the game's output buffer. Check `idle()` first so clear weather costs zero CPU.

```cpp
void hookedMixCallback(float* gameStereoOut, uint32_t frames) {
    storm::Synth* synth = g_synth.get();
    if (!synth || synth->idle()) return;

    float scratch[512 * 2];
    uint32_t offset = 0;
    while (offset < frames) {
        uint32_t n = frames - offset;
        if (n > 512) n = 512;
        synth->render(scratch, n);
        for (uint32_t i = 0; i < n * 2; ++i) {
            gameStereoOut[offset * 2 + i] += scratch[i];
        }
        offset += n;
    }
}
```

> **Note:** If the host expects planar (non-interleaved) channels (`L[]`, `R[]`), de-interleave `scratch[2 * i]` and `scratch[2 * i + 1]` into the host's left and right buffers.

### Option B: Opening your own device with miniaudio

If the game's audio engine is difficult to hook, you can open a dedicated stereo `ma_format_f32` device with [miniaudio](https://miniaud.io/) (`examples/miniaudio_play.cpp` demonstrates this setup):

```cpp
void dataCallback(ma_device* device, void* output, const void* /*input*/, ma_uint32 frameCount) {
    auto* synth = static_cast<storm::Synth*>(device->pUserData);
    synth->render(static_cast<float*>(output), frameCount);
}
```

## 3. Sample-rate changes and device outages

- **Sample-rate changes:** Never call `setSampleRate()` or `reset()` while `render()` can run on another thread. Either stop/unhook the audio thread, call `setSampleRate(newRate)`, and restart audio — or construct a new `Synth` instance on the new device and swap it safely during device teardown.
- **Audio-device outages / alt-tab stalls:** If the audio callback stops running for seconds and then resumes, call `synth->discardTransientEvents()` on the audio thread (before the next `render()`) or during device reset so pending thunder strikes or old impact voices do not fire all at once.

## 4. Pause menus and dialogue ducking

Use `setDuck(amount, seconds)` to smoothly mute or lower ambience during pause menus, cutscenes, or dialogue:

```cpp
// Entering pause menu: fade to silence over 0.15 s
synth->setDuck(1.0f, 0.15f);

// Leaving pause menu: restore over 0.35 s
synth->setDuck(0.0f, 0.35f);

// During NPC dialogue: duck to 60% amplitude (amount = 0.4) over 0.8 s
synth->setDuck(0.4f, 0.8f);
```

When `amount` reaches `1.0`, `render()` detects full mute, discards decaying transients, zeroes the output buffer, and skips synthesis while keeping preset morphs advancing smoothly.

## 5. Indoor / outdoor transitions and occlusion

Use `setMuffle(amount, seconds)` and `setShelterDetail(linear)` for entering buildings, caves, vehicles, or overhangs:

```cpp
// Player walks under a wooden porch or into a house during rain:
synth->setMuffle(0.85f, 0.6f);     // low-pass down toward 700 Hz and attenuate outdoor layers
synth->setShelterDetail(1.0f);     // keep nearby roof taps and eaves drips audible

// Player enters a deep underground bunker (no nearby roof rain):
synth->setMuffle(1.0f, 0.8f);
synth->setShelterDetail(0.0f);     // silence shelter roof taps and eaves drips

// Back outside:
synth->setMuffle(0.0f, 0.6f);
```

`setMuffle()` attenuates the outdoor bed/wind/impacts by up to `-8 dB` (`1 - 0.6 * muffle`) and sweeps a low-pass filter from `20 kHz` down to `700 Hz`. During rain, `Synth` blends in nearby roof taps and eaves drips *after* the low-pass filter, scaled by `ShelterDetail` (`0..2`, default `1`).

## 6. Syncing thunder with lightning visuals

To align thunder audio with visual lightning flashes in your mod:

1. Disable automatic random thunder if the game spawns all strikes explicitly:
   ```cpp
   synth->setThunderAuto(false);
   ```
2. When a lightning flash occurs at world position `strikePos`, compute normalized distance `distance01` (`0` = overhead, `1` = far horizon) and stereo pan (`-1` = hard left, `+1` = hard right) from the camera's right vector:
   ```cpp
   float pan = clamp(dot(normalize(strikePos - camPos), camRight), -1.0f, 1.0f);
   float dist01 = clamp(length(strikePos - camPos) / maxThunderDist, 0.0f, 1.0f);
   synth->triggerThunder(dist01, pan);
   ```
   - For `distance01 < 0.5`, the roll opens with a sharp high-frequency crack and slap-back echoes.
   - For `distance01 >= 0.5`, it produces a low, distant roll.
   - Pass `NAN` for `pan` to randomize stereo placement.
   - Up to 4 thunder voices can overlap; if all 4 are busy, a new trigger is ignored cleanly rather than cutting off an active roll.

## 7. Non-C++ hosts (C API)

For Rust, C#, Python `ctypes`, Godot GDExtension, or pure C hosts, include [include/stormsynth_c.h](../include/stormsynth_c.h) and compile one C++ translation unit with `#define STORMSYNTH_IMPLEMENTATION` and `#include "stormsynth.h"` (with `stormsynth_c.h` in the same directory). See [docs/api.md#c-api](api.md#c-api) and [examples/c_api_example.c](../examples/c_api_example.c).
