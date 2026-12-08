# Contributing to stormsynth

Thank you for helping improve **stormsynth**. Before opening a pull request, please review the project conventions and verification steps below.

## Building and running tests

stormsynth uses CMake with no external runtime dependencies:

```sh
cmake -B build -DSTORMSYNTH_BUILD_TESTS=ON -DSTORMSYNTH_BUILD_EXAMPLES=ON
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```

To inspect rendered loudness (integrated BS.1770 LUFS), peak level, and spectral centroid for every preset, run the analysis tool:

```sh
python tools/analyze.py
```

## Code style and architecture

- **C++17, standard library only.** Do not add third-party runtime dependencies to `include/stormsynth.h` or `include/stormsynth_c.h`.
- **Single-header library.** Keep the C++ implementation self-contained inside `include/stormsynth.h` under `#ifdef STORMSYNTH_IMPLEMENTATION`, and keep `include/stormsynth_c.h` in sync for C and FFI callers.
- **Real-time safety.** `Synth::render()` and all wait-free control setters must never allocate, lock, block, or perform I/O. See [docs/realtime.md](docs/realtime.md) for the full threading contract.
- **Determinism.** Optional surface layers and shelter detail use dedicated PRNG streams so enabling them does not change the random sequence of the core weather layers.

## Loudness rule (±1 LU)

Existing presets are calibrated to target integrated loudness levels documented in [docs/loudness.md](docs/loudness.md) and verified against `tests/loudness_table.json`:

- Do not alter the DSP or gains of existing presets in a way that shifts their integrated loudness by more than **±1 LU**.
- If an intentional DSP change shifts preset loudness, re-run `tools/analyze.py` and update `tests/loudness_table.json` and [docs/loudness.md](docs/loudness.md) in the same PR.

## Adding a new weather preset

See [docs/adding-a-preset.md](docs/adding-a-preset.md) for the step-by-step checklist covering `storm::Preset`, `Synth::presetParams`, `stormsynth_c.h`, loudness measurements, and the WebAssembly demo.

## Pull request checklist

- [ ] Built and passed tests (`STORMSYNTH_BUILD_TESTS=ON`, `ctest --output-on-failure`)
- [ ] Built examples (`STORMSYNTH_BUILD_EXAMPLES=ON`)
- [ ] Ran `python tools/analyze.py` and verified all presets stay within ±1 LU of `tests/loudness_table.json`
- [ ] Verified `render()` introduces no heap allocations, locks, or I/O
- [ ] Kept `include/stormsynth_c.h` in sync with any preset, macro, or API additions
- [ ] Updated documentation and `CHANGELOG.md`
