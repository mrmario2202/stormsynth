# Loudness and performance

Measured with `tools/analyze.py` on the canonical render of `examples/offline_render.cpp`. The numbers below are
what the library produces at **intensity 1, master 1, stereo width 1, no muffle**.

## Measured loudness

Measured with `tools/analyze.py`: 32 independent seeds x 60 s per preset, energy mean of the integrated LUFS values.
Intensity 1, master 1, stereo width 1, no muffle.

| Preset | Integrated LUFS | Sample peak (dBFS) | Spectral centroid (Hz) | SD of one 60 s seed | SD of reported value | Old documentation said |
|---|---:|---:|---:|---:|---:|---:|
| HeavyStorm | -19.52 | -6.02 | 548 | 0.53 | 0.07 | ~ -21 |
| SeaStorm | -19.58 | -6.02 | 285 | 0.33 | 0.02 | ~ -21 |
| Sandstorm | -21.60 | -6.02 | 788 | 0.72 | 0.11 | ~ -22 |
| Snow | -27.55 | -13.90 | 650 | 0.48 | 0.18 | ~ -24 |
| LightRain | -26.54 | -6.02 | 2147 | 0.29 | 0.01 | ~ -26 |
| VillageRain | -31.20 | -9.67 | 2251 | 0.28 | 0.08 | ~ -27 |
| ForestDrizzle | -32.99 | -16.17 | 1654 | 0.32 | 0.08 | ~ -29 |
| CityDrizzle | -34.11 | -10.87 | 2431 | 0.25 | 0.05 | ~ -30 |
| Overcast | -33.98 | -18.24 | 268 | 0.83 | 0.19 | ~ -36 |
| Dust | -38.00 | -17.77 | 1197 | 0.61 | 0.10 | ~ -38 |

(`Clear` is silence and is not measured.) The same values are stored in `tests/loudness_table.json`. Peak is the
maximum over all seeds, centroid the mean.

Compared with the original approximate claims (a single 20 s render): HeavyStorm, Sandstorm, LightRain and Dust agree
within about 1.5 LU. SeaStorm is 1.4 LU and Overcast 2.0 LU louder than claimed. Snow is 3.5 LU, VillageRain 4.2 LU,
ForestDrizzle 4.0 LU and CityDrizzle 4.1 LU quieter. The DSP is bit-identical to the original (tools/ab), so the
old figures came from a different measurement; the header comment now quotes this table.

The -6.02 dBFS peaks are the output limiter (threshold -6 dBFS). The hard ceiling after the soft clipper is 0.97
(-0.26 dBFS), also with master gain above 1.

## Method

* Render (`examples/offline_render.cpp`): 48 kHz stereo, `Synth(48000, seed)` with
  `seed = 1000 + 7919 * presetIndex + 104729 * k` for seed index k (`presetIndex` is the `storm::Preset` value),
  automatic thunder off, `setPreset(p, 1.0, 0.0)`, 4 s warm-up (discarded), then **60 s** measured in fixed blocks
  of 480 frames. HeavyStorm and SeaStorm get scripted thunder inside the measured section (3 s: distance 0.8,
  pan -0.4; 23 s: 0.95, pan 0.5; 43 s: 0.85, pan 0). k = 0 is the single render humans listen to.
* Integrated loudness per render: ITU-R BS.1770-4. K-weighting with the standard's 48 kHz biquads (stage 1
  `b=[1.53512485958697,-2.69169618940638,1.19839281085285] a=[1,-1.69065929318241,0.73248077421585]`, stage 2
  `b=[1,-2,1] a=[1,-1.99004745483398,0.99007225036621]`), 400 ms blocks, 75 % overlap, -70 LUFS absolute gate,
  -10 LU relative gate, L and R weighted 1.0. Cross-checked against `pyloudnorm` (within 0.05 LU).
* **Reported value** = energy mean of the K = 32 per-seed LUFS values: `10 log10(mean(10^(L_k/10)))`.
  32 x 60 s = 32 minutes of audio per preset, 5.3 hours in total, about 5 minutes of CPU.
* Why K = 32: the SD of a single 60 s render is 0.25-0.83 LU (table), so the SD of a mean of K seeds is about
  SD/sqrt(K) (0.15 LU at worst for K = 32). It was verified by measuring three independent sets of 32 seeds (seed
  indices 0-31, 32-63, 64-95): the SD of the reported value between sets is the "SD of reported value" column,
  **worst 0.19 LU (Overcast), all <= 0.2 LU**. (With K = 12 the worst case was 0.33 LU, too loose for a +-1 LU gate.)
* Sample peak: largest absolute sample over both channels and all seeds. Spectral centroid: first moment of the
  long-term average power spectrum of the mono mix (4096-point Hann frames, 50 % overlap), mean over seeds.
* The render is deterministic: the same build gives bit-identical audio, so a same-machine check drifts by 0.00 LU.
  Different compilers and C libraries round `exp`, `pow` and `tan` differently, which changes the random weather;
  averaging over seeds makes that irrelevant at the 1 LU level.

## Regenerate / check

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build
python tools/analyze.py --seeds 32                                    # render + print the table (about 5 minutes)
python tools/analyze.py --seeds 32 --sets 3 --write-table             # also measure the SD between sets, rewrite tests/loudness_table.json
python tools/analyze.py --seeds 32 --check tests/loudness_table.json --tolerance 1.0    # exit 1 on drift (what CI runs)
python tools/analyze.py path/to/wavs                                  # analyse existing WAVs (<Preset>.wav, <Preset>.s1.wav, ...)
build/examples/offline_render out 60                                  # just the human-listening WAVs (also --seeds K, --preset Name, --settings "v1,...")
```

Only numpy is required (scipy speeds up the filter). Run `--write-table` and review the diff whenever you change any DSP or preset.

## Performance

CPU time in **milliseconds per second of 48 kHz stereo audio** (single thread, block size 256, best of 3 runs of 60 s
after a 4 s warm-up), measured by `tools/bench.cpp` on GitHub Actions hosted runners (Release builds,
`-DSTORMSYNTH_BUILD_BENCH=ON`). 10 ms per second is 1 % of one core. Every CI run prints this table in its job summary.

| Preset | Windows MSVC | Ubuntu gcc | Ubuntu clang | macOS clang |
|---|---:|---:|---:|---:|
| LightRain | 3.17 | 2.17 | 3.15 | 2.57 |
| HeavyStorm | 3.28 | 2.35 | 3.36 | 2.29 |
| SeaStorm | 3.58 | 2.63 | 3.71 | 2.59 |
| Sandstorm | 4.06 | 2.96 | 4.26 | 2.80 |
| ForestDrizzle | 3.63 | 2.70 | 3.73 | 3.37 |
| VillageRain | 3.26 | 2.31 | 3.29 | 2.52 |
| CityDrizzle | 3.12 | 2.14 | 3.11 | 2.37 |
| Snow | 3.21 | 2.31 | 3.27 | 2.30 |
| Overcast | 2.15 | 1.53 | 2.16 | 1.50 |
| Dust | 2.74 | 1.94 | 2.84 | 2.05 |
| Stress: HeavyStorm + all five surfaces + muffle 0.5 + width 1.5 | 9.31 | 7.81 | 9.74 | 8.41 |

Every preset costs about 0.2-0.4 % of one core. The deliberately heavy stress case stays under 1 %. Hosted runners are shared
VMs, so expect a few tens of percent of run-to-run noise; a desktop CPU is usually faster.

Builds without SSE flush-to-zero (ARM, WASM, or `-DSTORMSYNTH_NO_FTZ`) zero tiny decaying state once per 64-sample
block instead of relying on the FPU flag. Without that, filters decaying into denormals made the stress case about
10x slower; with it, the no-FTZ build costs about the same as the default.

The loudness check also runs on all four CI platforms. Every preset matches `tests/loudness_table.json` within 0.01 LU on
MSVC, gcc and clang (Linux and macOS).
