# Real-Time Safety and DSP Contract

`stormsynth` is designed to run directly inside a real-time audio callback. This document details the threading contract, block-processing behavior, determinism, denormal handling, and output limiting implemented in [include/stormsynth.h](../include/stormsynth.h).

## Threading contract

### Wait-free control setters (any thread)

The following `storm::Synth` methods only store or fetch-add `std::atomic` fields and may be called from any thread at any time without locks or memory allocations:

- `setPreset`, `setDefaultFade`
- `setMacro` and all named wrappers (`setRainIntensity`, `setDropSize`, `setSurfaceMix`, `setWindSpeed`, `setGustiness`, `setWhistle`, `setSandGrit`, `setSurf`, `setThunderRate`, `setThunderDistance`, `setSnowHush`)
- `setMuffle`, `setShelterDetail`, `setStereoWidth`, `setMasterGain`, `setDuck`
- `setParam`
- `triggerThunder`, `setThunderAuto`
- `deserialize` (parses the input buffer on the stack, then writes atomics)

The corresponding getters (`macro`, `macroTarget`, `getParam`, `paramTarget`, `idle`, `sampleRate`) are also lock-free atomic loads (or read immutable setup state).

If multiple control operations depend on a strict relative order (for example, `setPreset` followed by `setParam`), call them from a single control thread.

### Audio thread (`render` and `discardTransientEvents`)

- `render(float* interleavedStereo, uint32_t frames)` must be called from **one thread at a time** (your audio callback).
- `render()` never allocates heap memory, never acquires locks or mutexes, never waits, and never performs I/O. It only touches memory owned by the `Synth` instance.
- `discardTransientEvents()` clears active impact and thunder voices and marks pending thunder requests as seen. Call it on the audio thread (or while the audio callback is stopped) when resuming after an audio-device outage so stale transients do not burst out.

### Non-concurrent setup (`setSampleRate`, `reset`)

- `setSampleRate(float sampleRate)` and `reset()` **must not run concurrently with `render()`**.
- Stop the audio callback (or synchronize outside the callback) before changing the sample rate or resetting the synthesizer. Note that `setSampleRate()` calls `reset()`, clearing all active voices, filter states, and morphs.

### Control-thread allocation (`serialize`)

- `serialize()` returns `std::string` and therefore allocates memory. Call it on a control or UI thread, never from the audio callback. (In the C API, `storm_serialize()` calls `Synth::serialize()` internally and shares the same rule.)

## 64-sample control granularity and ordering

Inside `render()`, audio is processed in internal chunks of **64 samples** (~1.33 ms at 48 kHz):

1. `pollControls()` reads the pending preset command, dirty-parameter bitmask, and thunder trigger counter.
2. `advanceFade()` steps any active preset fade and per-parameter glides.
3. `publishLive()` writes the current `cur_[]` parameters to `paramLive_[]` so `getParam()` and `macro()` reflect live morphed values.
4. `processChunk()` synthesizes up to 64 interleaved stereo `float` samples.

Ordering within a single 64-sample block:

- A pending `setPreset()` is applied before pending `setParam()` edits.
- Calling `setPreset()` clears `paramDirty_`, so any `setParam()` edits made *before* `setPreset()` that have not yet been polled by `render()` are discarded. `setParam()` calls made *after* `setPreset()` override the target preset's values cleanly.
- If `setPreset()` is called again mid-morph, the morph restarts smoothly from the current audible state (`cur_[]`), preventing clicks or discontinuities.

### Skipping work when `idle()`

`idle()` returns `true` when every layer gain is zero, all impact and thunder tails have finished decaying, and no preset fade or parameter glide is active. When `idle()` is `true`, callers may skip `render()` and output silence (zeroes).

Even when `render()` is called while muted via `setDuck(1.0f, ...)` or `setMasterGain(0.0f)`, `processChunk()` detects that output gain is below `1e-6`, clears decaying transient tails, zeroes the output buffer, and skips DSP synthesis while still advancing preset fades and control polling.

## Determinism

Given the same constructor `seed` (default `0x9E3779B9u`; `0` falls back to `0x9E3779B9u`) and the same sequence of control calls aligned to `render()` 64-sample chunk boundaries, `render()` produces bit-identical output on the same platform and build.

To preserve determinism across optional features, `stormsynth` uses isolated PRNG streams (`coverRng_`, `woodRng_`, `waterRng_`, `metalRng_`) for shelter rain/eaves detail and optional surface layers. Enabling wood, water, metal, or indoor shelter detail never alters the random number sequence of the core weather layers.

## Denormal handling (FTZ / DAZ)

Decaying IIR resonators and state-variable filters can fall into IEEE-754 subnormal numbers and trigger CPU stalls on x86/x64 processors.

- **x86 / x64 (SSE):** When `__SSE__`, `_M_X64`, or `_M_IX86_FP >= 1` is defined (and `STORMSYNTH_NO_FTZ` is not defined), `render()` saves the MXCSR register on entry, sets the Flush-To-Zero (`FTZ`, `0x8000`) and Denormals-Are-Zero (`DAZ`, `0x0040`) bits, and restores the original MXCSR on exit.
- **ARM and WebAssembly:** Where SSE MXCSR control is unavailable (`STORMSYNTH_FTZ == 0`), the DSP layers are structured so nothing decays into the denormal range while actively processed: impact voices carry finite sample lifetimes (`7 * tau`), thunder voices have finite lengths with a `0.4 s` release ramp, gust LFO targets stay bounded in `[0.12, 1.0]`, and silent/idle layers bypass filter evaluation altogether.

## Peak limiter and soft clipper

Every output frame passes through two safety stages after stereo width, DC blocking, occlusion muffling, ducking, and master gain:

1. **Smooth peak limiter:** Threshold at `0.5` (`-6 dBFS`), instant attack (`lim_ = 0.5 / peak`), and `250 ms` exponential release.
2. **Soft clipper safety net:** Above `0.7`, samples are compressed with `0.7 + 0.27 * tanh((|x| - 0.7) / 0.27)`.

Together, these guarantee that every output sample remains bounded at or below **0.97**, even if `setMasterGain()` is driven up to `4.0` or multiple thunder strikes overlap.

## CPU cost

For measured per-preset CPU benchmarks from CI, see the **Performance** section of [docs/loudness.md](loudness.md#performance).
