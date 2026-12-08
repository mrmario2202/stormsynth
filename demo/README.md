# stormsynth browser demo

Live demo of the library: the C++ header is compiled to WebAssembly (standalone module, no Emscripten JS glue)
and runs inside an `AudioWorklet`. Plain static files, no framework, no bundler. Published to GitHub Pages by
`.github/workflows/pages.yml`.

## Build and run locally

Needs Emscripten **4.0.10** (the version pinned in `build.sh`, `build.ps1` and the workflow).

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
~/emsdk/emsdk install 4.0.10 && ~/emsdk/emsdk activate 4.0.10   # emsdk.bat on Windows

bash demo/build.sh                      # or: powershell -File demo/build.ps1
python -m http.server -d demo/dist      # then open http://localhost:8000
node demo/test/verify.mjs               # headless checks (wasm, worklet, worker, WAV, helpers)
```

The build scripts use `em++` from `PATH`, otherwise `$EMSDK` or `~/emsdk` (no need to source `emsdk_env`). They
print raw and gzipped sizes and fail if the gzipped site exceeds 1 MB. Output goes to `demo/dist/` (gitignored).
Serve over `http://localhost` or `https://`: `AudioWorklet` needs a secure context.

## Layout

| Path | What |
|---|---|
| `src/wasm_entry.cpp` | Defines `STORMSYNTH_IMPLEMENTATION`, includes the header (C API included), adds fixed render/text buffers. |
| `web/engine.js` | Wasm wrapper shared by main thread, worklet and worker (no DOM, no `TextDecoder`); offline render + WAV encoder. |
| `web/worklet.js` | `AudioWorkletProcessor`: renders 128-frame quanta, applies control messages, posts telemetry ~30/s. |
| `web/wavworker.js` | Web Worker for "Download 30 s WAV" (own wasm instance, 48 kHz, fixed seed, deterministic). |
| `web/app.js`, `format.js` | UI, state, spectrogram, weather animation, share/export, URL hash. |
| `web/index.html`, `style.css` | Page and theme (light/dark tokens). |
| `test/verify.mjs` | Node checks run against `dist/`. |

## How it fits together

* The main thread compiles the wasm once, posts the `WebAssembly.Module` to the worklet (falls back to raw
  bytes) and keeps a second, never-rendered "shadow" synth that mirrors every control call. The shadow gives the
  exact settings string for Copy as C++ / Copy link / WAV, and the slider positions while stopped.
* While playing, the worklet reports every macro and param (`storm_get_macro` / `storm_get_param`) so sliders
  follow preset morphs. Peaks and RMS drive the L/R meter; the spectrogram uses an `AnalyserNode`.
* iOS: the context is created and resumed in the tap handler, `navigator.audioSession.type = "playback"` is set
  when available, and an interrupted context shows "Tap to resume".

## URL hash

`#p=HeavyStorm`, `#p=HeavyStorm&i=0.8`, or `#s=v1,BedGain:0.7,...` (exact settings, from "Copy link"). Anything
else opens on Light Rain.
