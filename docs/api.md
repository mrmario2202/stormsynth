# stormsynth API Reference

This document is the complete reference for the C++17 API ([include/stormsynth.h](../include/stormsynth.h)) and the C API ([include/stormsynth_c.h](../include/stormsynth_c.h)).

---

## Integration & Preprocessor Macros

Include `stormsynth.h` wherever you use the library. In **exactly one** `.cpp` translation unit, define `STORMSYNTH_IMPLEMENTATION` before including it:

```cpp
// In one .cpp file:
#define STORMSYNTH_IMPLEMENTATION
#include "stormsynth.h"

// Everywhere else:
#include "stormsynth.h"
```

| Macro | Effect |
| :--- | :--- |
| `STORMSYNTH_IMPLEMENTATION` | Emits the library implementation and (unless `STORMSYNTH_NO_C_API` is defined and `stormsynth_c.h` is absent) the `extern "C"` C API symbols. |
| `STORMSYNTH_NO_C_API` | Skips compiling the `storm_*` C API functions even when `stormsynth_c.h` is alongside `stormsynth.h`. |
| `STORMSYNTH_NO_FTZ` | Disables saving/setting/restoring SSE MXCSR FTZ/DAZ bits inside `Synth::render()`. |
| `STORMSYNTH_VERSION_MAJOR` | `1` |
| `STORMSYNTH_VERSION_MINOR` | `0` |
| `STORMSYNTH_VERSION_PATCH` | `0` |
| `STORMSYNTH_VERSION_STRING` | `"1.0.0"` |

---

## C++ API (`namespace storm`)

### Presets

```cpp
enum class Preset : uint8_t {
    Clear = 0,
    LightRain,
    HeavyStorm,
    SeaStorm,
    Sandstorm,
    ForestDrizzle,
    VillageRain,
    CityDrizzle,
    Snow,
    Overcast,
    Dust,
    Count
};
constexpr int kNumPresets = (int)Preset::Count; // 11
```

| Index | Enum | Name | Description (`presetDescription`) |
| ---: | :--- | :--- | :--- |
| 0 | `Preset::Clear` | `"Clear"` | Silence: every layer fades out |
| 1 | `Preset::LightRain` | `"LightRain"` | Steady shower on concrete, a few drips, light breeze |
| 2 | `Preset::HeavyStorm` | `"HeavyStorm"` | Downpour with rain sheets, gusty wind and occasional distant thunder |
| 3 | `Preset::SeaStorm` | `"SeaStorm"` | Storm over open water: bubbly rain, strong wind, rolling surf |
| 4 | `Preset::Sandstorm` | `"Sandstorm"` | Gusting, whistling wind with sand hiss and grit |
| 5 | `Preset::ForestDrizzle` | `"ForestDrizzle"` | Soft hiss, drops tapping leaves, canopy drips |
| 6 | `Preset::VillageRain` | `"VillageRain"` | Gentle rain on wooden roofs, eaves drips |
| 7 | `Preset::CityDrizzle` | `"CityDrizzle"` | Fine drizzle on hard city surfaces, sparse ticks |
| 8 | `Preset::Snow` | `"Snow"` | Hushed airy wind and a hollow mid-range breeze |
| 9 | `Preset::Overcast` | `"Overcast"` | Faint low breeze only |
| 10 | `Preset::Dust` | `"Dust"` | Airy draft with sparse grit |

#### Preset Free Functions

- `const char* presetName(Preset p);`  
  Returns the canonical name (e.g. `"HeavyStorm"`), or `"?"` if `p` is out of range.
- `const char* presetDescription(Preset p);`  
  Returns the one-line description, or `""` if `p` is out of range.
- `bool presetFromName(const char* name, Preset* out);`  
  Parses a preset name case-insensitively, ignoring `'_'`, `'-'`, and `' '` (so `"heavy_storm"` and `"heavy-storm"` match `Preset::HeavyStorm`). Also accepts `"None"` for `Preset::Clear`. Returns `false` if `name` or `out` is null or unrecognized.

---

### Macros (Friendly Control Layer)

```cpp
enum class Macro : uint8_t {
    RainIntensity = 0, DropSize, Concrete, Leaves, Wood, Water, Metal,
    WindSpeed, Gustiness, Whistle, SandGrit, Surf,
    ThunderRate, ThunderDistance, SnowHush,
    Muffle, ShelterDetail, StereoWidth, Master,
    Count
};
constexpr int kNumMacros = (int)Macro::Count; // 19

struct MacroInfo {
    const char* name;    // e.g. "RainIntensity"
    const char* label;   // e.g. "Rain intensity"
    const char* group;   // "Rain", "Surfaces", "Wind", "Thunder", "Space"
    const char* unit;    // "" or "/min"
    float min, max, def;
};
```

#### Macro Free Functions

- `const MacroInfo& macroInfo(int index);`  
  Returns metadata for `index` in `[0, kNumMacros)`, or a dummy entry (`{"?", "?", "", "", 0, 0, 0}`) if out of range.
- `inline const MacroInfo& macroInfo(Macro m);`
- `bool macroFromName(const char* name, Macro* out);`  
  Case-insensitive lookup ignoring `'_'`, `'-'`, and `' '`.

#### Macro Table

Each macro owns a disjoint set of underlying parameters (derived from `Synth::setMacro()` and `Synth::macroFrom()`). Reading a macro computes its value from its primary parameter, so macros automatically track preset morphs. Setting a macro writes its primary parameter directly and scales secondary parameters relative to their current targets (or canonical defaults when previously off). Gain macros use a cubic perceptual curve (`gain = max * x^3`).

| # | Name | Label | Group | Range | Unit | Default | Owns / Behavior |
| ---: | :--- | :--- | :--- | :--- | :--- | ---: | :--- |
| 0 | `RainIntensity` | `Rain intensity` | `Rain` | `0..1` | | `0` | Sets `BedGain = x^3`. Scales active `DropRate`, `LeafRate`, `WoodRate`, `WaterRate`, `MetalRate`, `DripRate` by `x / old` (or canonical rates when off). |
| 1 | `DropSize` | `Drop size` | `Rain` | `0..1` | | `0.2925` | Sets `DropFHi = 9000 * 0.25^x` (`9000` Hz at `0`, `2250` Hz at `1`). Proportionally scales `DropFLo`, `LeafFLo`, and `LeafFHi`. |
| 2 | `Concrete` | `Concrete` | `Surfaces` | `0..1` | | `0` | Sets `DropGain = x^3`. If `x > 0` and `DropRate <= 0`, starts `DropRate` at `30 + 470 * rainIntensity` (using `0.5` if rain intensity is `0`). |
| 3 | `Leaves` | `Leaves` | `Surfaces` | `0..1` | | `0` | Sets `LeafGain = x^3`. If `x > 0` and `LeafRate <= 0`, starts `LeafRate` at `15 + 185 * rainIntensity`. |
| 4 | `Wood` | `Wood` | `Surfaces` | `0..1` | | `0` | Sets `WoodGain = x^3`. If `x > 0` and `WoodRate <= 0`, starts `WoodRate` at `10 + 140 * rainIntensity`. |
| 5 | `Water` | `Water` | `Surfaces` | `0..1` | | `0` | Sets `WaterGain = x^3`. If `x > 0` and `WaterRate <= 0`, starts `WaterRate` at `20 + 380 * rainIntensity`. |
| 6 | `Metal` | `Metal` | `Surfaces` | `0..1` | | `0` | Sets `MetalGain = x^3`. If `x > 0` and `MetalRate <= 0`, starts `MetalRate` at `4 + 60 * rainIntensity`. |
| 7 | `WindSpeed` | `Wind speed` | `Wind` | `0..1` | | `0` | Sets `WindGain = x^3`. Scales `WindLow` by `(x / old)^3` (or `0.398 * x^3`, i.e. `-8 dB` max) and `WindFreq` by `(250 + 450x) / (250 + 450 * old)`. |
| 8 | `Gustiness` | `Gustiness` | `Wind` | `0..1` | | `0.5` | Sets `WindGust = x`. Scales `WindGustRate` by `(0.04 + 0.18x) / (0.04 + 0.18 * old)` and `BedGust` by `x / old` (or `0.7 * x`). |
| 9 | `Whistle` | `Whistle` | `Wind` | `0..1` | | `0.12` | Sets `WindQ = 0.5 + 2.5 * x` (`0.5..3.0`). |
| 10 | `SandGrit` | `Sand grit` | `Wind` | `0..1` | | `0` | Sets `GritGain = x^3`, scales `GritRate` by `x / old` (or `150 + 2850 * x`), and sets `SandEq = clamp((x - 0.4) * 2.5, 0, 1)`. |
| 11 | `Surf` | `Surf` | `Wind` | `0..1` | | `0` | Sets `SurfGain = x^3`. |
| 12 | `ThunderRate` | `Thunder rate` | `Thunder` | `0..10` | `/min` | `0` | Sets `ThunderRate = x`. Sets `ThunderGain = 0` when `x <= 0`, or `-2 dB` (`~0.7943`) if `x > 0` and `ThunderGain <= 0`. |
| 13 | `ThunderDistance` | `Thunder distance` | `Thunder` | `0..1` | | `0.6875` | Sets `ThunderNear = 0.8 * x` and `ThunderSpread = min(0.45, 1.0 - 0.8 * x)`. |
| 14 | `SnowHush` | `Snow hush` | `Wind` | `0..1` | | `0` | Sets `HollowGain = 0.5 * x^3` (`-6 dB` max). |
| 15 | `Muffle` | `Muffle (indoors)` | `Space` | `0..1` | | `0` | Calls `setMuffle(x, 0.15f)`. |
| 16 | `ShelterDetail` | `Shelter detail` | `Space` | `0..2` | | `1` | Calls `setShelterDetail(x)`. |
| 17 | `StereoWidth` | `Stereo width` | `Space` | `0..2` | | `1` | Calls `setStereoWidth(x)`. |
| 18 | `Master` | `Master` | `Space` | `0..2` | | `1` | Calls `setMasterGain(x)` (note `setMasterGain()` directly allows up to `4.0`). |

---

### Raw Parameters (Expert Layer)

```cpp
enum class Param : uint8_t {
    BedGain, BedHP, BedLP, BedMod, BedGust,
    DropRate, DropGain, DropFLo, DropFHi, DropRing,
    LeafRate, LeafGain, LeafFLo, LeafFHi, LeafRing,
    DripRate, DripGain,
    WoodRate, WoodGain,
    WaterRate, WaterGain,
    MetalRate, MetalGain,
    WindGain, WindFreq, WindQ, WindGust, WindGustRate, WindLow,
    GritGain, GritRate,
    SurfGain,
    ThunderRate, ThunderGain, ThunderNear, ThunderSpread,
    HollowGain,
    SandEq,
    Count
};
constexpr int kNumParams = (int)Param::Count; // 38

enum class Curve : uint8_t {
    Linear,   // show and drag linearly
    Log,      // frequencies, rates, times: drag on a log scale
    Gain      // linear amplitude: show as dB, drag on a perceptual (cubic) scale
};

struct ParamInfo {
    const char* name;         // also the key used by serialize()
    const char* group;
    const char* unit;         // "", "Hz", "/s", "/min", "s"
    const char* description;
    float min, max, def;
    Curve curve;
};
```

#### Parameter Free Functions

- `const ParamInfo& paramInfo(int index);`  
  Returns metadata for `index` in `[0, kNumParams)`, or a dummy entry (`{"?", "", "", "", 0, 0, 0, Curve::Linear}`) if out of range.
- `inline const ParamInfo& paramInfo(Param p);`
- `bool paramFromName(const char* name, Param* out);`  
  Case-insensitive lookup ignoring `'_'`, `'-'`, and `' '`.

#### Parameter Table (`kInfo`)

| # | Name | Group | Unit | Range | Default | Curve | Description |
| ---: | :--- | :--- | :--- | :--- | ---: | :--- | :--- |
| 0 | `BedGain` | `Rain bed` | | `0..2` | `0` | `Gain` | Level of the filtered pink-noise rain bed (also sand and snow hiss) |
| 1 | `BedHP` | `Rain bed` | `Hz` | `20..8000` | `600` | `Log` | Rain bed high-pass corner |
| 2 | `BedLP` | `Rain bed` | `Hz` | `500..18000` | `7000` | `Log` | Rain bed low-pass corner |
| 3 | `BedMod` | `Rain bed` | | `0..1` | `0.2` | `Linear` | Slow random level drift of the bed |
| 4 | `BedGust` | `Rain bed` | | `0..1` | `0` | `Linear` | How much wind gusts swell the bed (rain sheets) |
| 5 | `DropRate` | `Concrete` | `/s` | `0..1000` | `0` | `Log` | Concrete impacts per second |
| 6 | `DropGain` | `Concrete` | | `0..2` | `0` | `Gain` | Concrete impact level |
| 7 | `DropFLo` | `Concrete` | `Hz` | `100..12000` | `1500` | `Log` | Lowest tick pitch (big drops) |
| 8 | `DropFHi` | `Concrete` | `Hz` | `200..16000` | `6000` | `Log` | Highest tick pitch (small drops) |
| 9 | `DropRing` | `Concrete` | `s` | `0.0001..0.003` | `0.0007` | `Log` | Tick ring time |
| 10 | `LeafRate` | `Leaves` | `/s` | `0..600` | `0` | `Log` | Leaf taps per second |
| 11 | `LeafGain` | `Leaves` | | `0..2` | `0` | `Gain` | Leaf tap level |
| 12 | `LeafFLo` | `Leaves` | `Hz` | `100..8000` | `600` | `Log` | Lowest leaf tap pitch |
| 13 | `LeafFHi` | `Leaves` | `Hz` | `200..10000` | `2500` | `Log` | Highest leaf tap pitch |
| 14 | `LeafRing` | `Leaves` | `s` | `0.001..0.03` | `0.005` | `Log` | Leaf tap ring time |
| 15 | `DripRate` | `Drips` | `/s` | `0..10` | `0` | `Log` | Eaves / canopy drips per second |
| 16 | `DripGain` | `Drips` | | `0..2` | `0` | `Gain` | Drip level |
| 17 | `WoodRate` | `Wood` | `/s` | `0..600` | `0` | `Log` | Knocks on wood per second |
| 18 | `WoodGain` | `Wood` | | `0..2` | `0` | `Gain` | Wood knock level |
| 19 | `WaterRate` | `Water` | `/s` | `0..800` | `0` | `Log` | Drops into water per second |
| 20 | `WaterGain` | `Water` | | `0..2` | `0` | `Gain` | Water plink and bubble level |
| 21 | `MetalRate` | `Metal` | `/s` | `0..300` | `0` | `Log` | Tinks on metal per second |
| 22 | `MetalGain` | `Metal` | | `0..2` | `0` | `Gain` | Metal tink level |
| 23 | `WindGain` | `Wind` | | `0..2` | `0` | `Gain` | Wind band level |
| 24 | `WindFreq` | `Wind` | `Hz` | `80..2000` | `400` | `Log` | Wind band centre |
| 25 | `WindQ` | `Wind` | | `0.3..5` | `0.8` | `Log` | Wind band resonance (whistle) |
| 26 | `WindGust` | `Wind` | | `0..1` | `0.5` | `Linear` | Gust depth |
| 27 | `WindGustRate` | `Wind` | `Hz` | `0.01..1` | `0.1` | `Log` | Gust speed |
| 28 | `WindLow` | `Wind` | | `0..2` | `0` | `Gain` | Low wind rumble level |
| 29 | `GritGain` | `Sand` | | `0..2` | `0` | `Gain` | Sand / dust particle level |
| 30 | `GritRate` | `Sand` | `/s` | `0..6000` | `0` | `Log` | Particles per second |
| 31 | `SurfGain` | `Surf` | | `0..2` | `0` | `Gain` | Surf swell level |
| 32 | `ThunderRate` | `Thunder` | `/min` | `0..10` | `0` | `Linear` | Automatic thunder rolls per minute |
| 33 | `ThunderGain` | `Thunder` | | `0..2` | `0` | `Gain` | Thunder level |
| 34 | `ThunderNear` | `Thunder` | | `0..1` | `0.55` | `Linear` | Nearest automatic strike (0 = overhead, 1 = far) |
| 35 | `ThunderSpread` | `Thunder` | | `0..1` | `0.45` | `Linear` | Distance range of automatic strikes |
| 36 | `HollowGain` | `Wind` | | `0..2` | `0` | `Gain` | Hollow mid-range wind (snow hush) |
| 37 | `SandEq` | `Rain bed` | | `0..1` | `0` | `Linear` | 3.2 kHz cut on sand hiss and grit (long-listening comfort) |

---

### `class storm::Synth`

`Synth` is non-copyable (`Synth(const Synth&) = delete; Synth& operator=(const Synth&) = delete;`).

#### Constructor

- `explicit Synth(float sampleRate = 48000.0f, uint32_t seed = 0x9E3779B9u);`  
  If `sampleRate <= 8000.0f`, defaults to `48000.0f`. If `seed == 0`, uses `0x9E3779B9u`. Starts in `Preset::Clear` (`idle() == true`).

#### Layer 1: Presets

- `void setPreset(Preset p, float intensity = 1.0f, float fadeSeconds = -1.0f);`  
  Morphs continuously from the current audible state to `p` at `intensity` (`0..1`, non-finite treated as `1.0f`). `fadeSeconds < 0` uses the default fade (`4.0f` s initially); `0` jumps immediately; positive values are clamped to `6553.0f` s in `0.1` s steps. Discards unpolled prior `setParam()` edits.
- `void setDefaultFade(float seconds);`  
  Sets the default fade duration used when `fadeSeconds < 0` (clamped `0..6553.0f`, non-finite resets to `4.0f`).

#### Layer 2: Macros

- `void setMacro(Macro m, float value);`
- `float macro(Macro m) const;` — live value following active preset morphs (updated every 64 samples).
- `float macroTarget(Macro m) const;` — target value the macro is heading toward.
- Named convenience wrappers:
  - `void setRainIntensity(float v)`
  - `void setDropSize(float v)`
  - `void setSurfaceMix(float concrete, float leaves, float wood, float water, float metal)`
  - `void setWindSpeed(float v)`
  - `void setGustiness(float v)`
  - `void setWhistle(float v)`
  - `void setSandGrit(float v)`
  - `void setSurf(float v)`
  - `void setThunderRate(float perMinute)`
  - `void setThunderDistance(float v)`
  - `void setSnowHush(float v)`

#### Output Stage

- `void setMuffle(float amount, float seconds = 1.0f);`  
  Indoor/shelter occlusion (`amount` clamped `0..1`, `seconds` time constant clamped `0.005..30.0f`). At `1.0`, attenuates outdoor layers by `-8 dB` (`1 - 0.6 * amount`) and sweeps a low-pass filter from `20 kHz` down to `700 Hz`. During rain, nearby roof taps and eaves drips are blended in after the low-pass.
- `void setShelterDetail(float linear);`  
  Level of the nearby roof taps and eaves drips while muffled (`0..2`, default `1`, smoothed ~80 ms).
- `void setStereoWidth(float width);`  
  Mid/side stereo width (`0..2`, default `1`: `0` = mono, `1` = natural, `2` = extra wide; smoothed ~80 ms).
- `void setMasterGain(float linear);`  
  Linear output gain (`0..4`, default `1`, smoothed ~80 ms).
- `void setDuck(float amount, float seconds = 0.35f);`  
  Output ducking (`0` = none, `1` = silent; `seconds` time constant clamped `0.005..30.0f`).

#### Layer 3: Raw Parameters

- `void setParam(Param p, float value, float glideSeconds = 0.1f);`  
  Glides parameter `p` (clamped to `[min, max]`, non-finite resets to `def`) over `glideSeconds` (`0..60.0f`). Overrides any active preset morph for that parameter.
- `float getParam(Param p) const;` — live value (updated every 64 samples).
- `float paramTarget(Param p) const;` — target value from the last `setPreset()` or `setParam()`.

#### Events

- `void triggerThunder(float distance01 = 0.85f, float pan = NAN);`  
  Triggers a thunder roll immediately. `distance01` in `0..1` (`< 0.5` opens with a close crack and slap-back echoes; `>= 0.5` is a distant rumble). `pan` in `-1..+1` (left to right), or `NAN` for random placement. Ignored if all 4 thunder voices are busy.
- `void setThunderAuto(bool enabled);`  
  Enables/disables automatic random thunder triggered from `ThunderRate` (default `true`).

#### State Serialization

- `std::string serialize() const;`  
  Returns a compact text representation of every target parameter differing from its default plus non-default output-stage controls (`Muffle`, `ShelterDetail`, `StereoWidth`, `Master`). Example:
  ```text
  v1,BedGain:0.707945764,DropRate:420,Muffle:0.5
  ```
  Always uses `'.'` as the decimal separator regardless of C locale.
- `bool deserialize(const char* text, float glideSeconds = 0.1f);`  
  Applies a serialized string, resetting every omitted parameter and output-stage control (`Muffle`, `ShelterDetail`, `StereoWidth`, `Master`) to its default. Note: `Muffle` uses a fixed `0.15 s` smoothing constant when deserialized; `setParam()` uses `glideSeconds`. Unknown keys are ignored for forward compatibility.  
  Also accepts preset link strings (`#` and leading spaces are stripped):
  - `"p=HeavyStorm"` (calls `setPreset(Preset::HeavyStorm, 1.0f, glideSeconds)`)
  - `"p=HeavyStorm&i=0.8"` (calls `setPreset(Preset::HeavyStorm, 0.8f, glideSeconds)`)  
  Returns `false` without modifying state if `text` is null or malformed.

#### Audio Thread & Setup

- `void render(float* interleavedStereo, uint32_t frames);`  
  Synthesizes `frames` interleaved stereo `float32` frames (`2 * frames` floats). Output is capped at `<= 0.97` by a `-6 dBFS` peak limiter and soft clipper. No-op if `interleavedStereo == nullptr`.
- `void discardTransientEvents();`  
  Drops active impact and thunder voices and clears pending thunder triggers without changing weather parameters or active morphs.
- `bool idle() const;`  
  Returns `true` when all layers are silent, no tails are decaying, and no morph or glide is active.
- `void setSampleRate(float sampleRate);`  
  Updates sample rate (`> 8000.0f`, else `48000.0f`) and calls `reset()`.
- `float sampleRate() const;`
- `void reset();`  
  Resets all filters, voices, PRNG sub-streams, and morphs to `Preset::Clear` (preserving the constructor seed and target output-stage atomics).
- `static void presetParams(Preset p, float intensity, float* outParams);`  
  Writes `kNumParams` (`38`) raw parameter values for preset `p` at `intensity` (`0..1`) into `outParams`.

---

## URL Hash Schema (Web Demo)

The WebAssembly demo at `https://mrmario2202.github.io/stormsynth/` reads and writes the URL fragment:

- `#p=HeavyStorm` — opens on preset `HeavyStorm` at intensity `1.0`.
- `#p=HeavyStorm&i=0.8` — opens on `HeavyStorm` at intensity `0.8`.
- `#s=v1,BedGain:0.707945764,DropRate:420` — opens with exact `serialize()` settings. The serialized alphabet is restricted to `[A-Za-z0-9,:.+-]`, requiring no URL percent-encoding.
- Unknown or malformed hashes are ignored and the demo starts on `LightRain`.

---

## Thread Safety Summary

| Function / Method | Thread Safety | Allocates? |
| :--- | :--- | :--- |
| `Synth(...)`, `~Synth()`, `setSampleRate()`, `reset()` | Must **not** run concurrently with `render()` or control calls | No |
| `setPreset()`, `setDefaultFade()`, `setMacro()`, named macro wrappers, `setParam()`, `setMuffle()`, `setShelterDetail()`, `setStereoWidth()`, `setMasterGain()`, `setDuck()`, `triggerThunder()`, `setThunderAuto()` | Wait-free; safe from any thread (use one control thread if relative order matters) | No |
| `deserialize()` | Wait-free atomic writes after stack-only parsing; safe from any thread | No |
| `macro()`, `macroTarget()`, `getParam()`, `paramTarget()`, `idle()`, `sampleRate()` | Lock-free atomic reads; safe from any thread | No |
| `render()`, `discardTransientEvents()` | Single audio thread at a time (never concurrently with `setSampleRate`/`reset`/`render`) | No |
| `serialize()` | Control thread only (never call from audio callback) | Yes (`std::string`) |
| `presetName()`, `presetDescription()`, `presetFromName()`, `paramInfo()`, `paramFromName()`, `macroInfo()`, `macroFromName()`, `presetParams()` | Read-only / pure functions (caller owns `out`/`outParams`) | No |

---

## C API (`include/stormsynth_c.h`)

When `stormsynth_c.h` sits in the same directory as `stormsynth.h` and `STORMSYNTH_NO_C_API` is not defined, defining `STORMSYNTH_IMPLEMENTATION` in one `.cpp` file automatically emits all `extern "C"` symbols declared in `stormsynth_c.h`.

### Types & Enums

```c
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
```

Preset enum constants (`STORM_PRESET_*`):
`STORM_PRESET_CLEAR = 0`, `STORM_PRESET_LIGHT_RAIN`, `STORM_PRESET_HEAVY_STORM`, `STORM_PRESET_SEA_STORM`, `STORM_PRESET_SANDSTORM`, `STORM_PRESET_FOREST_DRIZZLE`, `STORM_PRESET_VILLAGE_RAIN`, `STORM_PRESET_CITY_DRIZZLE`, `STORM_PRESET_SNOW`, `STORM_PRESET_OVERCAST`, `STORM_PRESET_DUST`.

Macro enum constants (`STORM_MACRO_*`):
`STORM_MACRO_RAIN_INTENSITY = 0`, `STORM_MACRO_DROP_SIZE`, `STORM_MACRO_CONCRETE`, `STORM_MACRO_LEAVES`, `STORM_MACRO_WOOD`, `STORM_MACRO_WATER`, `STORM_MACRO_METAL`, `STORM_MACRO_WIND_SPEED`, `STORM_MACRO_GUSTINESS`, `STORM_MACRO_WHISTLE`, `STORM_MACRO_SAND_GRIT`, `STORM_MACRO_SURF`, `STORM_MACRO_THUNDER_RATE`, `STORM_MACRO_THUNDER_DISTANCE`, `STORM_MACRO_SNOW_HUSH`, `STORM_MACRO_MUFFLE`, `STORM_MACRO_SHELTER_DETAIL`, `STORM_MACRO_STEREO_WIDTH`, `STORM_MACRO_MASTER`.

### Functions

#### Lifecycle (not concurrently with `storm_render`)
- `storm_synth* storm_create(float sampleRate, uint32_t seed);` (returns `NULL` on allocation failure)
- `void storm_destroy(storm_synth* s);`
- `void storm_set_sample_rate(storm_synth* s, float sampleRate);`
- `void storm_reset(storm_synth* s);`
- `int storm_version(void);` (`10000 * major + 100 * minor + patch`, returns `10000` for `1.0.0`)

#### Control (any thread, wait-free)
- `void storm_set_preset(storm_synth* s, int preset, float intensity, float fadeSeconds);`
- `void storm_set_default_fade(storm_synth* s, float seconds);`
- `void storm_set_macro(storm_synth* s, int macro, float value);`
- `float storm_get_macro(const storm_synth* s, int macro);`
- `float storm_get_macro_target(const storm_synth* s, int macro);`
- `void storm_set_param(storm_synth* s, int param, float value, float glideSeconds);`
- `float storm_get_param(const storm_synth* s, int param);`
- `float storm_get_param_target(const storm_synth* s, int param);`
- `void storm_set_muffle(storm_synth* s, float amount, float seconds);`
- `void storm_set_duck(storm_synth* s, float amount, float seconds);`
- `void storm_set_master_gain(storm_synth* s, float linear);`
- `void storm_set_shelter_detail(storm_synth* s, float linear);` (0..2, default 1)
- `void storm_set_stereo_width(storm_synth* s, float width);` (0..2, default 1)
- `void storm_trigger_thunder(storm_synth* s, float distance01, float pan);`
- `void storm_set_thunder_auto(storm_synth* s, int enabled);`

`ShelterDetail` and `StereoWidth` can also be set with `storm_set_macro(s, STORM_MACRO_SHELTER_DETAIL, v)` and `storm_set_macro(s, STORM_MACRO_STEREO_WIDTH, v)`.

#### Audio Thread
- `void storm_discard_transient_events(storm_synth* s);` (drop pending impacts and thunder, e.g. after a device outage)
- `void storm_render(storm_synth* s, float* interleavedStereo, uint32_t frames);` (zero-fills `interleavedStereo` if `s == NULL`)
- `int storm_idle(const storm_synth* s);`

#### State (control thread; `storm_serialize` allocates)
- `size_t storm_serialize(const storm_synth* s, char* buf, size_t cap);` (returns full length; writes at most `cap - 1` chars plus NUL terminator)
- `int storm_deserialize(storm_synth* s, const char* text, float glideSeconds);` (`1` on success, `0` on failure)

#### Metadata
- `int storm_preset_count(void);`
- `const char* storm_preset_name(int preset);`
- `const char* storm_preset_description(int preset);`
- `int storm_preset_from_name(const char* name);` (`-1` if unknown)
- `int storm_param_count(void);`
- `int storm_param_info(int param, storm_param_info_t* out);` (`0` if out of range)
- `int storm_macro_count(void);`
- `int storm_macro_info(int macro, storm_macro_info_t* out);` (`0` if out of range)
