# stormsynth

Procedural rain, wind and thunder for games. No samples. One header. MIT.

[![Play the live demo](https://img.shields.io/badge/%E2%96%B6_Play_the_live_demo-1f6feb?style=for-the-badge)](https://mrmario2202.github.io/stormsynth/)

[Play the live demo](https://mrmario2202.github.io/stormsynth/)

<!-- PREVIEW_VIDEO: replace this comment with the user-attachments URL of docs/media/preview.mp4 (drag the file into the GitHub README editor); GitHub shows a bare video URL as an inline player with sound. -->

[![Demo: drizzle to storm with a thunder strike (click to play with sound)](docs/media/preview.gif)](https://mrmario2202.github.io/stormsynth/)

<sub>Silent preview. [Watch the 28 s clip with sound](docs/media/preview.mp4), or [play it live](https://mrmario2202.github.io/stormsynth/).</sub>

## Presets

| Preset | Description | Demo |
| :--- | :--- | :--- |
| `LightRain` | Steady shower on concrete, a few drips, light breeze | [listen](https://mrmario2202.github.io/stormsynth/#p=LightRain) |
| `HeavyStorm` | Downpour with rain sheets, gusty wind and occasional distant thunder | [listen](https://mrmario2202.github.io/stormsynth/#p=HeavyStorm) |
| `SeaStorm` | Storm over open water: bubbly rain, strong wind, rolling surf | [listen](https://mrmario2202.github.io/stormsynth/#p=SeaStorm) |
| `Sandstorm` | Gusting, whistling wind with sand hiss and grit | [listen](https://mrmario2202.github.io/stormsynth/#p=Sandstorm) |
| `ForestDrizzle` | Soft hiss, drops tapping leaves, canopy drips | [listen](https://mrmario2202.github.io/stormsynth/#p=ForestDrizzle) |
| `VillageRain` | Gentle rain on wooden roofs, eaves drips | [listen](https://mrmario2202.github.io/stormsynth/#p=VillageRain) |
| `CityDrizzle` | Fine drizzle on hard city surfaces, sparse ticks | [listen](https://mrmario2202.github.io/stormsynth/#p=CityDrizzle) |
| `Snow` | Hushed airy wind and a hollow mid-range breeze | [listen](https://mrmario2202.github.io/stormsynth/#p=Snow) |
| `Overcast` | Faint low breeze only | [listen](https://mrmario2202.github.io/stormsynth/#p=Overcast) |
| `Dust` | Airy draft with sparse grit | [listen](https://mrmario2202.github.io/stormsynth/#p=Dust) |

`storm::Preset::Clear` fades every layer out to silence.

## Quick start

Define `STORMSYNTH_IMPLEMENTATION` in **one** `.cpp` file and include [include/stormsynth.h](include/stormsynth.h):

```cpp
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

storm::Synth synth(48000.0f);
synth.setPreset(storm::Preset::HeavyStorm, 1.0f, 3.0f);  // morph in over 3 s

// In your audio callback (interleaved stereo float32):
synth.render(outputBuffer, frameCount);
```

### miniaudio callback

With [miniaudio](https://miniaud.io/) configured for `ma_format_f32` and `2` channels (see [examples/miniaudio_play.cpp](examples/miniaudio_play.cpp)):

```cpp
void data_callback(ma_device* pDevice, void* pOutput, const void* /*pInput*/, ma_uint32 frameCount) {
    auto* synth = static_cast<storm::Synth*>(pDevice->pUserData);
    synth->render(static_cast<float*>(pOutput), frameCount);
}
```

### Integrating into a DLL mod

- Create `storm::Synth` once the host audio device sample rate is known, and destroy it only after unhooking or stopping audio.
- All control setters (`setPreset`, `setMacro`, `setParam`, `setMuffle`, `setDuck`, `triggerThunder`, `deserialize`) are wait-free atomic writes safe from the game thread.
- Call `render()` only from the audio callback thread. Never call `setSampleRate()` or `reset()` concurrently with `render()`.
- Check `idle()` to skip `render()` when weather is clear and all tails have decayed.

See [docs/integration-dll.md](docs/integration-dll.md) for mixer hooks, pause-menu ducking, indoor occlusion, and lightning-synced thunder.

## Three control layers

1. **Presets (`setPreset`)** — Smooth, continuous morphing between 11 weather states at a chosen `intensity` (`0..1`) and fade time.
2. **Macros (`setMacro` / named wrappers)** — 19 high-level handles (`RainIntensity`, `DropSize`, `Concrete`, `Leaves`, `Wood`, `Water`, `Metal`, `WindSpeed`, `Gustiness`, `Whistle`, `SandGrit`, `Surf`, `ThunderRate`, `ThunderDistance`, `SnowHush`, `Muffle`, `ShelterDetail`, `StereoWidth`, `Master`).
3. **Raw parameters (`setParam`)** — 38 DSP parameters (`storm::Param`) with per-parameter glide times, plus `serialize()` / `deserialize()` text snapshots.

## Documentation

- **API reference:** [docs/api.md](docs/api.md) — every C++ and C type, macro mapping, parameter table, serialization format, and URL hash schema.
- **Real-time contract:** [docs/realtime.md](docs/realtime.md) — wait-free threading guarantees, 64-sample control blocks, determinism, denormal handling, and the `-6 dBFS` peak limiter.
- **Loudness & benchmarks:** [docs/loudness.md](docs/loudness.md) — integrated BS.1770 LUFS calibration and CI CPU benchmarks. Measured at intensity `1.0`, master `1.0`: `HeavyStorm` / `SeaStorm` ~ `-19.5 LUFS`, `Sandstorm` ~ `-21.6`, `LightRain` ~ `-26.5`, `Snow` ~ `-27.6`, `VillageRain` ~ `-31.2`, `ForestDrizzle` ~ `-33.0`, `Overcast` ~ `-34.0`, `CityDrizzle` ~ `-34.1`, `Dust` ~ `-38.0`.
- **DLL & mod guide:** [docs/integration-dll.md](docs/integration-dll.md).
- **Adding a preset:** [docs/adding-a-preset.md](docs/adding-a-preset.md).

## C API / FFI

Place [include/stormsynth_c.h](include/stormsynth_c.h) alongside [include/stormsynth.h](include/stormsynth.h) and compile one `.cpp` file with `STORMSYNTH_IMPLEMENTATION`. All `storm_*` symbols are exported with `extern "C"` linkage for C, Rust, C#, Python `ctypes`, Godot GDExtension, and WebAssembly. See [examples/c_api_example.c](examples/c_api_example.c).

## Building & tests

```sh
cmake -B build -DSTORMSYNTH_BUILD_TESTS=ON -DSTORMSYNTH_BUILD_EXAMPLES=ON
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```

For CMake consumers, link against the `INTERFACE` target `stormsynth::stormsynth`.

- Examples: [examples/miniaudio_play.cpp](examples/miniaudio_play.cpp), [examples/offline_render.cpp](examples/offline_render.cpp), [examples/sdl3_example.cpp](examples/sdl3_example.cpp), [examples/c_api_example.c](examples/c_api_example.c)
- Acoustic analysis: `python tools/analyze.py` renders each preset and reports integrated LUFS, peak, and spectral centroid.

## WebAssembly demo

The interactive browser demo lives in `demo/` and is compiled to WebAssembly and deployed to GitHub Pages (`https://mrmario2202.github.io/stormsynth/`) by GitHub Actions.

## Prior art

**garjan** (Rust, GPL-3.0) pioneered procedural ambient weather synthesis in a similar spirit. `stormsynth` is an independent C/C++17 single-header implementation under the MIT license, designed for zero-allocation real-time audio callbacks and WebAssembly playback in the browser.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [docs/adding-a-preset.md](docs/adding-a-preset.md).

## Credits

Extracted and generalized from the procedural weather audio of the [NieRWeather](https://github.com/mrmario2202/NieRWeather) mod (MIT, same author).

## License

MIT — see [LICENSE](LICENSE).
