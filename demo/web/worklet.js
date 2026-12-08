// worklet.js - AudioWorkletProcessor that runs stormsynth (WebAssembly) in the audio thread.
// Control messages arrive on the port and are applied immediately; they take effect before the next render
// quantum. Telemetry (peaks, RMS, every macro and param) goes back ~30 times a second as one Float32Array.
import { Engine, SEED } from './engine.js';

const N_MACROS = 19, N_PARAMS = 38;      // checked against the module's own counts below
const HEAD = 4;                          // telemetry layout: peakL, peakR, rmsL, rmsR, macros..., params...

class StormProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.eng = null;
    this.h = 0;
    this.telemetry = true;
    try {
      const eng = new Engine(options.processorOptions.wasm);   // WebAssembly.Module or ArrayBuffer
      if (eng.x.storm_macro_count() !== N_MACROS || eng.x.storm_param_count() !== N_PARAMS) {
        throw new Error('module/worklet API mismatch');
      }
      this.h = eng.create(sampleRate, SEED);   // `sampleRate` is the AudioWorkletGlobalScope global
      if (!this.h) throw new Error('storm_create failed');
      this.eng = eng;
    } catch (e) {
      this.port.postMessage({ type: 'error', message: String((e && e.message) || e) });
      return;
    }
    this.out = new Float32Array(HEAD + N_MACROS + N_PARAMS);
    this.sinceReport = 0;
    this.reportEvery = Math.max(128, Math.round(sampleRate / 30));
    this.accPeakL = 0; this.accPeakR = 0; this.accSqL = 0; this.accSqR = 0; this.accN = 0;
    this.port.onmessage = (e) => this.onMessage(e.data);
    this.port.postMessage({ type: 'ready', sampleRate });
  }

  onMessage(m) {
    const x = this.eng.x, h = this.h;
    switch (m.t) {
      case 'preset': x.storm_set_preset(h, m.i, m.inten, m.fade); break;
      case 'macro': x.storm_set_macro(h, m.i, m.v); break;
      case 'param': x.storm_set_param(h, m.i, m.v, m.g); break;
      case 'thunder': x.storm_trigger_thunder(h, m.d, m.p); break;
      case 'deser': this.eng.deserialize(h, m.s, m.g); break;
      case 'duck': x.storm_set_duck(h, m.a, m.s); break;
      case 'telemetry': this.telemetry = !!m.on; break;
    }
  }

  process(inputs, outputs) {
    const o = outputs[0];
    if (!this.eng || !o || o.length === 0) return true;
    const L = o[0], R = o.length > 1 ? o[1] : null, n = L.length;   // 128 frames
    const eng = this.eng;
    eng.render(this.h, n);
    const a = eng.audio;             // interleaved; view is rebuilt only if memory.buffer changed
    let pl = this.accPeakL, pr = this.accPeakR, sl = 0, sr = 0;
    for (let i = 0; i < n; i++) {
      const l = a[2 * i], r = a[2 * i + 1];
      L[i] = l;
      if (R) R[i] = r;
      const al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
      if (al > pl) pl = al;
      if (ar > pr) pr = ar;
      sl += l * l; sr += r * r;
    }
    this.accPeakL = pl; this.accPeakR = pr;
    this.accSqL += sl; this.accSqR += sr; this.accN += n;
    this.sinceReport += n;
    if (this.sinceReport >= this.reportEvery) {
      this.sinceReport = 0;
      if (this.telemetry) this.report();
      this.accPeakL = this.accPeakR = this.accSqL = this.accSqR = 0; this.accN = 0;
    }
    return true;
  }

  report() {
    const x = this.eng.x, h = this.h, out = this.out, cnt = this.accN || 1;
    out[0] = this.accPeakL; out[1] = this.accPeakR;
    out[2] = Math.sqrt(this.accSqL / cnt); out[3] = Math.sqrt(this.accSqR / cnt);
    for (let i = 0; i < N_MACROS; i++) out[HEAD + i] = x.storm_get_macro(h, i);
    for (let i = 0; i < N_PARAMS; i++) out[HEAD + N_MACROS + i] = x.storm_get_param(h, i);
    this.port.postMessage(out);      // structured clone copies; `out` is reused
  }
}

registerProcessor('stormsynth', StormProcessor);
