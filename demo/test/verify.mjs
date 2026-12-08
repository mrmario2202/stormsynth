// Node verification for the demo (no browser needed). Run after build:  node demo/test/verify.mjs
// Covers: wasm imports/exports, render sanity (HeavyStorm), serialize<->deserialize round trip, determinism,
// the real worklet and worker modules driven with mocked globals, WAV header, and the pure helpers.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const dist = path.resolve(here, '..', 'dist');
const wasmBytes = fs.readFileSync(path.join(dist, 'stormsynth.wasm'));
let failures = 0, checks = 0;
function ok(cond, msg) { checks++; if (!cond) { failures++; console.log('  FAIL: ' + msg); } else console.log('  ok:   ' + msg); }
const imp = (f) => import(pathToFileURL(path.join(dist, f)).href);

const { Engine, SEED, encodeWav16, renderOffline } = await imp('engine.js');
const F = await imp('format.js');

// ---------------------------------------------------------------- module shape
console.log('module');
const module = new WebAssembly.Module(wasmBytes);
const imports = WebAssembly.Module.imports(module), exports_ = WebAssembly.Module.exports(module).map((e) => e.name);
console.log('  imports:', imports.length ? imports.map((i) => i.module + '.' + i.name).join(', ') : '(none)');
ok(exports_.includes('memory') && exports_.includes('storm_create') && exports_.includes('storm_render'), 'exports memory + storm_* API');
const eng = new Engine(module);
const meta = eng.metadata();
ok(meta.presets.length === 11 && meta.macros.length === 19 && meta.params.length === 38, 'metadata counts 11/19/38');
ok(meta.presets[2].name === 'HeavyStorm' && meta.presets[2].desc.startsWith('Downpour'), 'preset name + description read from wasm memory');
ok(meta.macros.map((m) => m.group).filter((g, i, a) => a.indexOf(g) === i).join() === 'Rain,Surfaces,Wind,Thunder,Space', 'macro groups in order Rain,Surfaces,Wind,Thunder,Space');
ok(meta.params[0].name === 'BedGain' && meta.params[0].curve === 2 && meta.params[5].curve === 1, 'param info (name, curve) decoded');
ok(eng.x.storm_version() === 10000, 'storm_version 1.0.0');

// ---------------------------------------------------------------- render sanity
console.log('render HeavyStorm, 2 s @ 48 kHz in 128-frame blocks (as the worklet does)');
function renderBlocks(e, h, seconds, sr) {
  const n = Math.round(seconds * sr), out = new Float32Array(n * 2);
  for (let d = 0; d < n; d += 128) {
    const k = Math.min(128, n - d);
    e.render(h, k);
    out.set(e.audio.subarray(0, k * 2), d * 2);
  }
  return out;
}
const h = eng.create(48000, SEED);
const HEAVY = eng.presetFromName('HeavyStorm');
ok(HEAVY === 2, 'presetFromName("HeavyStorm") = 2');
eng.x.storm_set_preset(h, HEAVY, 1, 0);
const pcm = renderBlocks(eng, h, 2, 48000);
let peak = 0, sq = 0, finite = true;
for (const v of pcm) { if (!Number.isFinite(v)) finite = false; const a = Math.abs(v); if (a > peak) peak = a; sq += v * v; }
const rms = Math.sqrt(sq / pcm.length);
ok(finite, 'all samples finite');
ok(peak <= 0.97, 'peak ' + peak.toFixed(3) + ' <= 0.97');
ok(rms > 0.01, 'non-silent, rms ' + rms.toFixed(4) + ' (' + (20 * Math.log10(rms)).toFixed(1) + ' dBFS)');
ok(eng.x.storm_get_macro(h, meta.macros.find((m) => m.name === 'RainIntensity').index) > 0.5, 'live RainIntensity macro reads back > 0.5');
ok(eng.x.storm_get_param(h, 0) > 0, 'live BedGain param reads back > 0');

// ---------------------------------------------------------------- serialize / deserialize round trip
console.log('serialize round trip');
eng.x.storm_set_macro(h, meta.macros.find((m) => m.name === 'Master').index, 0.8);
eng.x.storm_set_param(h, 1, 900, 0.1);                 // BedHP
const s1 = eng.serialize(h);
ok(/^v1(,[A-Za-z0-9]+:[-+0-9.eE]+)+$/.test(s1), 'serialize format ok: ' + s1.slice(0, 70) + '...');
const h2 = eng.create(48000, SEED);
ok(eng.deserialize(h2, s1, 0) === 1, 'deserialize accepted');
const s2 = eng.serialize(h2);
ok(s1 === s2, 'serialize(deserialize(s)) === s');
ok(eng.deserialize(h2, 'garbage', 0) === 0, 'garbage rejected');
ok(eng.deserialize(h2, 'p=HeavyStorm&i=0.5', 0) === 1, 'p=Name&i= accepted');
// determinism: same seed + same settings -> identical samples
const a = eng.create(48000, SEED), b = eng.create(48000, SEED);
eng.deserialize(a, s1, 0); eng.deserialize(b, s1, 0);
const ra = renderBlocks(eng, a, 1, 48000), rb = renderBlocks(eng, b, 1, 48000);
ok(ra.every((v, i) => v === rb[i]), 'same seed + settings renders bit-identical audio');
[h, h2, a, b].forEach((x) => eng.destroy(x));

// ---------------------------------------------------------------- the real worklet module, mocked scope
console.log('worklet.js (mocked AudioWorkletGlobalScope)');
let Registered = null;
globalThis.sampleRate = 44100;
globalThis.AudioWorkletProcessor = class { constructor() { this.port = { posted: [], postMessage(m) { this.posted.push(m); }, onmessage: null }; } };
globalThis.registerProcessor = (name, cls) => { Registered = { name, cls }; };
await imp('worklet.js');
ok(Registered && Registered.name === 'stormsynth', 'registers processor "stormsynth"');
const proc = new Registered.cls({ processorOptions: { wasm: module } });
ok(proc.port.posted[0] && proc.port.posted[0].type === 'ready', 'posts ready');
const send = (m) => proc.port.onmessage({ data: m });
send({ t: 'preset', i: HEAVY, inten: 1, fade: 0 });
send({ t: 'macro', i: meta.macros.find((m) => m.name === 'Master').index, v: 1.5 });
send({ t: 'thunder', d: 0.2, p: -0.5 });
const L = new Float32Array(128), R = new Float32Array(128);
let wpeak = 0, wfinite = true, wsum = 0;
const nBlocks = Math.round(2 * 44100 / 128);
for (let i = 0; i < nBlocks; i++) {
  proc.process([], [[L, R]]);
  for (let k = 0; k < 128; k++) { const m = Math.max(Math.abs(L[k]), Math.abs(R[k])); if (!Number.isFinite(m)) wfinite = false; if (m > wpeak) wpeak = m; wsum += L[k] * L[k]; }
}
ok(wfinite && wpeak > 0.05 && wpeak <= 0.97, 'worklet output finite, non-silent, peak ' + wpeak.toFixed(3) + ' <= 0.97 at master 1.5');
const tele = proc.port.posted.filter((m) => m instanceof Float32Array);
ok(tele.length >= 50 && tele.length <= 70, 'telemetry ~30/s (' + tele.length + ' messages in 2 s)');
const last = tele[tele.length - 1];
ok(last.length === 4 + 19 + 38 && last[0] > 0 && last[2] > 0, 'telemetry layout and levels (peakL ' + last[0].toFixed(3) + ', rmsL ' + last[2].toFixed(3) + ')');
ok(last[4 + 0] > 0.5, 'telemetry carries live macros (RainIntensity ' + last[4].toFixed(2) + ')');
send({ t: 'deser', s: 'v1,BedGain:0.5', g: 0 });
send({ t: 'telemetry', on: false });
const before = proc.port.posted.length;
for (let i = 0; i < 400; i++) proc.process([], [[L, R]]);
ok(proc.port.posted.length === before, 'telemetry can be switched off');
const mono = new Float32Array(128);
proc.process([], [[mono]]);
ok(true, 'mono output (1 channel) does not throw');
const bad = new Registered.cls({ processorOptions: { wasm: new ArrayBuffer(8) } });
ok(bad.port.posted[0] && bad.port.posted[0].type === 'error', 'bad wasm: posts error message instead of throwing');
const viaBytes = new Registered.cls({ processorOptions: { wasm: wasmBytes.buffer.slice(wasmBytes.byteOffset, wasmBytes.byteOffset + wasmBytes.byteLength) } });
ok(viaBytes.port.posted[0] && viaBytes.port.posted[0].type === 'ready', 'ArrayBuffer fallback also instantiates');

// ---------------------------------------------------------------- WAV encoder + worker module
console.log('WAV');
const t0 = Date.now();
const pcm16 = renderOffline(eng, 'p=HeavyStorm', 30, 48000);
const dt = Date.now() - t0;
const wav = encodeWav16(pcm16, 48000, 2);
const dv = new DataView(wav), tag = (o) => String.fromCharCode(dv.getUint8(o), dv.getUint8(o + 1), dv.getUint8(o + 2), dv.getUint8(o + 3));
ok(tag(0) === 'RIFF' && tag(8) === 'WAVE' && tag(12) === 'fmt ' && tag(36) === 'data', 'RIFF/WAVE/fmt/data tags');
ok(dv.getUint16(20, true) === 1 && dv.getUint16(22, true) === 2 && dv.getUint32(24, true) === 48000 && dv.getUint16(34, true) === 16, 'PCM, 2 ch, 48000 Hz, 16 bit');
ok(dv.getUint32(28, true) === 48000 * 4 && dv.getUint16(32, true) === 4, 'byte rate and block align');
ok(dv.getUint32(40, true) === 30 * 48000 * 4 && wav.byteLength === 44 + 30 * 48000 * 4 && dv.getUint32(4, true) === wav.byteLength - 8, 'sizes: 30 s = ' + wav.byteLength + ' bytes');
let wp = 0; for (const v of pcm16) { const a2 = Math.abs(v); if (a2 > wp) wp = a2; }
ok(wp > 1000 && wp <= Math.round(0.97 * 32767) + 1, '16-bit peak ' + wp + ' within (1000, 0.97 FS]');
console.log('  (30 s rendered in ' + dt + ' ms)');
// the actual worker module with a mocked scope
const posted = [];
globalThis.self = { postMessage: (m) => posted.push(m), onmessage: null };
await imp('wavworker.js');
globalThis.self.onmessage({ data: { wasm: module, settings: s1, seconds: 1, sampleRate: 48000 } });
const done = posted.find((m) => m.type === 'done');
ok(done && done.wav.byteLength === 44 + 48000 * 4 && posted.some((m) => m.type === 'progress'), 'wavworker.js: progress + done messages, 1 s WAV');
posted.length = 0;
globalThis.self.onmessage({ data: { wasm: module, settings: 'nonsense', seconds: 1, sampleRate: 48000 } });
ok(posted.some((m) => m.type === 'error'), 'wavworker.js: bad settings reported as error');

// ---------------------------------------------------------------- pure helpers
console.log('format.js');
ok(F.splitCamel('HeavyStorm') === 'Heavy Storm' && F.splitCamel('BedHP') === 'Bed HP' && F.splitCamel('CityDrizzle') === 'City Drizzle', 'splitCamel');
let worst = 0;
for (const p of meta.params) {
  for (const t of [0, 0.001, 0.25, 0.5, 0.999, 1]) {
    const v = F.tToValue(p, t), back = F.valueToT(p, v);
    if (v < p.min - 1e-6 || v > p.max + 1e-6) ok(false, p.name + ' value out of range at t=' + t);
    if (!(p.curve === 1 && p.min <= 0 && t > 0 && t < 0.001)) worst = Math.max(worst, Math.abs(back - t));
  }
}
ok(worst < 1e-3, 'valueToT(tToValue(t)) round-trips for all 38 params (worst error ' + worst.toExponential(1) + ')');
ok(F.formatParam(meta.params[0], 0) === 'off' && F.formatParam(meta.params[0], 1) === '0.0 dB', 'gain 0 -> "off", 1.0 -> "0.0 dB"');
ok(F.formatMacro(meta.macros[0], 0.5) === '50%' && F.formatMacro(meta.macros.find((m) => m.name === 'ThunderRate'), 3) === '3.0 /min' && F.formatMacro(meta.macros.find((m) => m.name === 'Master'), 1) === '1.00×', 'macro formats: % , /min, x');
ok(JSON.stringify(F.parseHash('#p=HeavyStorm&i=0.8')) === '{"kind":"preset","name":"HeavyStorm","intensity":0.8}', 'parseHash preset + intensity');
ok(F.parseHash('#s=' + s1).kind === 'settings' && F.parseHash('#bogus') === null && F.parseHash('#s=v1,<script>') === null && F.parseHash('') === null, 'parseHash settings / unknown / malicious');
const cpp = F.toCpp('v1,BedGain:0.707945764,DropRate:420,Muffle:0.5', 'custom');
ok(cpp === '// stormsynth settings: custom\nsynth.deserialize("v1,BedGain:0.707945764,DropRate:420,Muffle:0.5");\n// Equivalent individual calls (every parameter not listed is at its default):\n// synth.setParam(storm::Param::BedGain, 0.707945764f);\n// synth.setParam(storm::Param::DropRate, 420.0f);\n// synth.setMuffle(0.5f);\n', 'toCpp output');

console.log('\n' + (failures ? failures + ' of ' + checks + ' checks FAILED' : 'all ' + checks + ' checks passed'));
process.exit(failures ? 1 : 0);
