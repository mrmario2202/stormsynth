// engine.js - thin JS wrapper around the stormsynth WebAssembly module (standalone wasm, no Emscripten glue).
// Pure ES module with no DOM, TextDecoder or Web Audio dependency, so it loads in the main thread, in a Web
// Worker, in an AudioWorkletGlobalScope and in Node (tests).

export const SEED = 0x53544f52;       // same seed everywhere, so offline renders are deterministic
export const WAV_RATE = 48000;
export const WAV_SECONDS = 30;

// ---------------------------------------------------------------- imports
// The module built by build.sh has no imports at all. If a future toolchain adds some (WASI / env), every
// function import gets a harmless stub instead of failing instantiation.
export function makeImports(module, getMemory) {
  const dv = () => new DataView(getMemory().buffer);
  const stubs = {
    proc_exit: (code) => { throw new Error('proc_exit(' + code + ')'); },
    abort: () => { throw new Error('abort'); },
    _abort_js: () => { throw new Error('abort'); },
    fd_write: (fd, iov, iovcnt, pnum) => {
      const d = dv(); let n = 0;
      for (let i = 0; i < iovcnt; i++) n += d.getUint32(iov + i * 8 + 4, true);
      d.setUint32(pnum, n, true);
      return 0;
    },
    environ_sizes_get: (pc, ps) => { const d = dv(); d.setUint32(pc, 0, true); d.setUint32(ps, 0, true); return 0; },
    args_sizes_get: (pc, ps) => { const d = dv(); d.setUint32(pc, 0, true); d.setUint32(ps, 0, true); return 0; },
    clock_time_get: (id, prec, ptr) => { dv().setBigUint64(ptr, 0n, true); return 0; },
    random_get: (ptr, len) => { new Uint8Array(getMemory().buffer, ptr, len).fill(0x5a); return 0; },
  };
  const imports = {};
  for (const d of WebAssembly.Module.imports(module)) {
    const ns = imports[d.module] || (imports[d.module] = {});
    if (d.kind === 'function') ns[d.name] = stubs[d.name] || (() => 0);
  }
  return imports;
}

// ---------------------------------------------------------------- engine
export class Engine {
  // src: WebAssembly.Module (preferred) or ArrayBuffer / Uint8Array of the .wasm bytes. Synchronous.
  constructor(src) {
    const module = src instanceof WebAssembly.Module ? src : new WebAssembly.Module(src);
    let memory = null;
    const inst = new WebAssembly.Instance(module, makeImports(module, () => memory));
    this.x = inst.exports;
    memory = this.x.memory;
    if (this.x._initialize) this.x._initialize();
    this.mem = memory;
    this._buf = null;
    this._u8 = null;
    this._f32 = null;
    this._dv = null;
    this.textPtr = this.x.storm_demo_text();
    this.textCap = this.x.storm_demo_text_capacity();
    this.audioPtr = this.x.storm_demo_audio();
    this.audioFrames = this.x.storm_demo_audio_frames();
  }

  // Views are cached; they are rebuilt only if the memory buffer was replaced (growth is disabled, so this
  // normally never happens, but the check is one pointer compare).
  _views() {
    const b = this.mem.buffer;
    if (b !== this._buf) {
      this._buf = b;
      this._u8 = new Uint8Array(b);
      this._f32 = new Float32Array(b, this.audioPtr, this.audioFrames * 2);
      this._dv = new DataView(b);
    }
  }
  get u8() { this._views(); return this._u8; }
  get audio() { this._views(); return this._f32; }       // interleaved stereo render buffer
  get dv() { this._views(); return this._dv; }

  // ASCII C strings (the library only emits ASCII), decoded by hand: no TextDecoder in worklets.
  readCStr(ptr) {
    const u8 = this.u8;
    let s = '';
    for (let i = ptr; u8[i] !== 0 && i < u8.length; i++) s += String.fromCharCode(u8[i]);
    return s;
  }
  // Writes s (ASCII) into the shared scratch buffer, NUL terminated. Returns its address, or 0 if too long.
  writeText(s) {
    if (s.length >= this.textCap) return 0;
    const u8 = this.u8, p = this.textPtr;
    for (let i = 0; i < s.length; i++) u8[p + i] = s.charCodeAt(i) & 0x7f;
    u8[p + s.length] = 0;
    return p;
  }

  create(sampleRate, seed = SEED) { return this.x.storm_create(sampleRate, seed); }
  destroy(h) { this.x.storm_destroy(h); }
  render(h, frames) { this.x.storm_render(h, this.audioPtr, frames); }

  serialize(h) {
    const n = this.x.storm_serialize(h, this.textPtr, this.textCap);
    return n < this.textCap ? this.readCStr(this.textPtr) : '';
  }
  deserialize(h, text, glide = 0.1) {
    const p = this.writeText(text);
    return p ? this.x.storm_deserialize(h, p, glide) : 0;
  }
  presetFromName(name) {
    const p = this.writeText(name);
    return p ? this.x.storm_preset_from_name(p) : -1;
  }

  // Everything the UI needs to build itself, read from the library (single source of truth).
  metadata() {
    const x = this.x, p = this.textPtr, rd = (o) => this.readCStr(this.dv.getUint32(p + o, true));
    const presets = [];
    for (let i = 0, n = x.storm_preset_count(); i < n; i++) {
      presets.push({ index: i, name: this.readCStr(x.storm_preset_name(i)), desc: this.readCStr(x.storm_preset_description(i)) });
    }
    const macros = [];
    for (let i = 0, n = x.storm_macro_count(); i < n; i++) {
      x.storm_macro_info(i, p);   // struct: 4 char* (name, label, group, unit), then min, max, def (f32)
      const dv = this.dv;
      macros.push({ index: i, name: rd(0), label: rd(4), group: rd(8), unit: rd(12),
        min: dv.getFloat32(p + 16, true), max: dv.getFloat32(p + 20, true), def: dv.getFloat32(p + 24, true) });
    }
    const params = [];
    for (let i = 0, n = x.storm_param_count(); i < n; i++) {
      x.storm_param_info(i, p);   // 4 char* (name, group, unit, description), min, max, def (f32), curve (i32)
      const dv = this.dv;
      params.push({ index: i, name: rd(0), group: rd(4), unit: rd(8), desc: rd(12),
        min: dv.getFloat32(p + 16, true), max: dv.getFloat32(p + 20, true), def: dv.getFloat32(p + 24, true),
        curve: dv.getInt32(p + 28, true) });
    }
    return { presets, macros, params };
  }
}

// ---------------------------------------------------------------- offline render + WAV (used by the worker)
export function encodeWav16(int16, sampleRate, channels) {
  const dataBytes = int16.length * 2;
  const out = new ArrayBuffer(44 + dataBytes);
  const dv = new DataView(out);
  const tag = (o, s) => { for (let i = 0; i < 4; i++) dv.setUint8(o + i, s.charCodeAt(i)); };
  tag(0, 'RIFF'); dv.setUint32(4, 36 + dataBytes, true); tag(8, 'WAVE');
  tag(12, 'fmt '); dv.setUint32(16, 16, true); dv.setUint16(20, 1, true); dv.setUint16(22, channels, true);
  dv.setUint32(24, sampleRate, true); dv.setUint32(28, sampleRate * channels * 2, true);
  dv.setUint16(32, channels * 2, true); dv.setUint16(34, 16, true);
  tag(36, 'data'); dv.setUint32(40, dataBytes, true);
  new Int16Array(out, 44).set(int16);   // 44 is a multiple of 2; little-endian platforms only (all browsers)
  return out;
}

// Fresh synth, apply `settings` (a serialize() string or "p=Name&i=x"), render `seconds` of stereo audio.
// onProgress(0..1) is called after each chunk. Returns the 16-bit interleaved samples.
export function renderOffline(engine, settings, seconds, sampleRate, onProgress) {
  const h = engine.create(sampleRate, SEED);
  if (!h) throw new Error('storm_create failed');
  try {
    if (!engine.deserialize(h, settings, 0)) throw new Error('settings rejected by deserialize');
    const total = Math.round(seconds * sampleRate), chunk = engine.audioFrames;
    const pcm = new Int16Array(total * 2);
    for (let done = 0; done < total;) {
      const n = Math.min(chunk, total - done);
      engine.render(h, n);
      const a = engine.audio, o = done * 2;
      for (let i = 0; i < n * 2; i++) {
        const v = a[i] < -1 ? -1 : a[i] > 1 ? 1 : a[i];
        pcm[o + i] = Math.round(v < 0 ? v * 32768 : v * 32767);
      }
      done += n;
      if (onProgress) onProgress(done / total);
    }
    return pcm;
  } finally {
    engine.destroy(h);
  }
}
