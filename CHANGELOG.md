# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-07

### Added
- Single-header C++17 weather ambience synthesizer (`include/stormsynth.h`) with zero external runtime dependencies and no audio samples.
- 10 weather presets (`LightRain`, `HeavyStorm`, `SeaStorm`, `Sandstorm`, `ForestDrizzle`, `VillageRain`, `CityDrizzle`, `Snow`, `Overcast`, `Dust`) plus `Clear` for fading to silence.
- 19 macro controls (`RainIntensity`, `DropSize`, `Concrete`, `Leaves`, `Wood`, `Water`, `Metal`, `WindSpeed`, `Gustiness`, `Whistle`, `SandGrit`, `Surf`, `ThunderRate`, `ThunderDistance`, `SnowHush`, `Muffle`, `ShelterDetail`, `StereoWidth`, `Master`).
- 38 raw DSP parameters (`storm::Param`) with smooth preset morphing and per-parameter glides.
- Surface impact synthesis for concrete, leaves, drips, wood, water (with rising Minnaert bubble chirps), and metal.
- Output stage with indoor/shelter occlusion (`setMuffle`, `setShelterDetail`), mid/side stereo width (`setStereoWidth`), ducking (`setDuck`), master gain (`setMasterGain`), a `-6 dBFS` peak limiter, and a soft clipper capping output at `0.97`.
- Compact text state serialization (`serialize` / `deserialize`) supporting both `v1,...` strings and `p=<Preset>&i=<intensity>` links.
- C API header (`include/stormsynth_c.h`) exported with `extern "C"` linkage for C and FFI hosts.
- Browser-based WebAssembly live demo (`demo/`) with preset deep linking and state sharing.
