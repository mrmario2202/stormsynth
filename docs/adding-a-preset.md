# Adding a New Weather Preset

This guide walks through adding a new weather preset to **stormsynth**. Follow every step to keep the C++ header, C API, loudness calibration, tests, and WebAssembly demo in sync.

> **Important:** Do not modify the DSP or gains of existing presets without re-measuring and updating `tests/loudness_table.json` and [docs/loudness.md](loudness.md). All presets must stay within ±1 LU of their documented loudness.

## Checklist

### 1. Add the C++ enum value, name, and description

In [include/stormsynth.h](../include/stormsynth.h):

1. Add a new enumerator to `storm::Preset` **before `Count`**:
   ```cpp
   enum class Preset : uint8_t {
       ...
       Dust,
       YourNewPreset,
       Count
   };
   ```
2. Add the matching canonical name to `kPresetNames[kNumPresets]` and a concise one-line description to `kPresetDesc[kNumPresets]` at the exact same index.

### 2. Define the preset parameters in `Synth::presetParams`

In `Synth::presetParams()` inside [include/stormsynth.h](../include/stormsynth.h), add a `case Preset::YourNewPreset:` block:

- Set gain parameters in **dB** relative to each layer's calibrated `0 dB` (`~ -20 LUFS` solo). Unset gain parameters default to silent (`0.0f`).
- Set non-gain parameters (frequencies in `Hz`, rates in `/s` or `/min`, ring times in `s`, modulation depth in `0..1`) to their target values at `intensity = 1.0`.
- Remember that `presetParams()` automatically scales gains by `pow(intensity, 0.8f)`, impact/grit rates by `0.3f + 0.7f * intensity`, and `ThunderRate` linearly by `intensity`.

### 3. Add the C enum constant

In [include/stormsynth_c.h](../include/stormsynth_c.h), add the matching `STORM_PRESET_*` constant in the exact same order as `storm::Preset`:

```c
enum {
    STORM_PRESET_CLEAR = 0, ..., STORM_PRESET_DUST, STORM_PRESET_YOUR_NEW_PRESET
};
```

### 4. Render and measure loudness

Add your preset to the test render list if applicable, build the project, and run `tools/analyze.py` to render each preset and measure its integrated LUFS (BS.1770), sample peak, and spectral centroid:

```sh
cmake -B build -DSTORMSYNTH_BUILD_TESTS=ON -DSTORMSYNTH_BUILD_EXAMPLES=ON
cmake --build build --config Release
python tools/analyze.py
```

### 5. Update the loudness table and docs

Record the measured integrated LUFS (and peak/centroid if listed) for your preset in:

- `tests/loudness_table.json`
- [docs/loudness.md](loudness.md)
- The preset tables in [README.md](../README.md) and [docs/api.md](api.md)

Run the test suite to verify everything passes:

```sh
ctest --test-dir build --output-on-failure -C Release
```

### 6. Check the WebAssembly demo

The browser demo in `demo/` reads preset count, names, and descriptions dynamically from the C API (`storm_preset_count`, `storm_preset_name`, `storm_preset_description`), so rebuilding the demo normally displays a chip for the new preset automatically. Build or open the demo and check that the new preset chip appears, plays cleanly, and deep-links via `#p=YourNewPreset`.

### 7. Update `CHANGELOG.md`

Add an entry under `[Unreleased]` (or the target version) in [CHANGELOG.md](../CHANGELOG.md).

## Developer reference: NieRWeather A/B check

`tools/ab/ab_check.cpp` is a developer-only comparison tool against the original NieRWeather audio code; it does not need to be modified when adding new presets unless you are verifying legacy parity.
