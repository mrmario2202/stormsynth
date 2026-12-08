// app.js - stormsynth live demo. Main thread: UI, state, Web Audio graph, canvases.
//
// Data flow
//   * A "shadow" copy of the synth (same wasm, never rendered) receives every control call. It is the source
//     of truth for the settings string (Copy as C++ / link / WAV) and for slider positions while stopped.
//   * The same control calls are posted to the AudioWorklet, which renders the sound and reports live
//     values (macros, params, peaks) ~30 times a second so the UI follows preset morphs.
import { Engine, SEED, WAV_RATE, WAV_SECONDS } from './engine.js';
import { splitCamel, valueToT, tToValue, formatMacro, formatParam, parseHash, toCpp } from './format.js';

const $ = (id) => document.getElementById(id);
const WASM_URL = new URL('./stormsynth.wasm', import.meta.url);
const WORKLET_URL = new URL('./worklet.js', import.meta.url);
const WORKER_URL = new URL('./wavworker.js', import.meta.url);
const HEAD = 4;                       // telemetry header (peakL, peakR, rmsL, rmsR), then macros, then params
const REDUCED = matchMedia('(prefers-reduced-motion: reduce)');

const S = {
  module: null, bytes: null, modPromise: null,
  eng: null, h: 0, meta: null,
  ready: false,
  ctx: null, node: null, analyser: null,
  state: 'idle',                      // idle | starting | playing | interrupted
  want: false,                        // the user wants sound
  stopTimer: 0,
  activePreset: null, intensity: 1,   // non-null while the settings are exactly a preset
  fade: 3,
  live: null,                         // latest telemetry Float32Array
  uiDirty: true,
  nMacros: 0,
};
let macroUi = [], paramUi = [];

// ---------------------------------------------------------------- small utils
let toastTimer = 0;
function toast(msg, ms = 2400) {
  const t = $('toast');
  t.textContent = msg;
  t.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove('show'), ms);
}
function fatal(msg) { const f = $('fatal'); f.textContent = msg; f.hidden = false; }
const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);

// ---------------------------------------------------------------- wasm
async function loadModule() {
  if (typeof WebAssembly !== 'object') throw new Error('This browser does not support WebAssembly.');
  const r = await fetch(WASM_URL);
  if (!r.ok) throw new Error('Could not load stormsynth.wasm (' + r.status + ')');
  S.bytes = await r.arrayBuffer();
  S.module = await WebAssembly.compile(S.bytes);
  return S.module;
}

// ---------------------------------------------------------------- control layer (shadow + worklet)
const X = () => S.eng.x;
function post(m) { if (S.node) S.node.port.postMessage(m); }
const playing = () => S.state === 'playing';

function ctlPreset(i, intensity) {
  const fade = playing() ? S.fade : 0;
  X().storm_set_preset(S.h, i, intensity, fade);
  post({ t: 'preset', i, inten: intensity, fade });
  S.activePreset = i; S.intensity = intensity;
  S.uiDirty = true; refreshChips();
}
function ctlMacro(i, v) {
  X().storm_set_macro(S.h, i, v);
  post({ t: 'macro', i, v });
  S.activePreset = null; S.uiDirty = true; refreshChips();
}
function ctlParam(i, v) {
  X().storm_set_param(S.h, i, v, 0.08);
  post({ t: 'param', i, v, g: 0.08 });
  S.activePreset = null; S.uiDirty = true; refreshChips();
}
function ctlSettings(text) {
  const g = playing() ? S.fade : 0;
  if (!S.eng.deserialize(S.h, text, g)) return false;
  post({ t: 'deser', s: text, g });
  S.activePreset = null; S.uiDirty = true; refreshChips();
  return true;
}
function currentSettings() { return S.eng.serialize(S.h); }
function currentLabel() { return S.activePreset != null ? S.meta.presets[S.activePreset].name : 'custom'; }

// ---------------------------------------------------------------- audio start / stop
function setState(st) {
  S.state = st;
  const b = $('play');
  b.dataset.state = st;
  const label = st === 'playing' ? 'Stop' : st === 'starting' ? 'Starting' : st === 'interrupted' ? 'Tap to resume' : 'Play';
  $('play-label').textContent = label;
  b.disabled = st === 'starting';
  const dot = $('status-dot');
  dot.className = 'dot' + (st === 'playing' ? ' live' : st === 'interrupted' ? ' warn' : '');
  $('status-text').textContent = st === 'playing' ? 'Live · ' + Math.round(S.ctx.sampleRate / 1000 * 10) / 10 + ' kHz'
    : st === 'interrupted' ? 'Paused by the system' : st === 'starting' ? 'Starting' : 'Stopped';
  S.uiDirty = true;
}

function createNode(ctx, wasm) {
  return new Promise((resolve, reject) => {
    const node = new AudioWorkletNode(ctx, 'stormsynth', {
      numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2], processorOptions: { wasm },
    });
    const timer = setTimeout(() => reject(new Error('The audio worklet did not start')), 6000);
    node.onprocessorerror = () => { clearTimeout(timer); reject(new Error('The audio worklet crashed')); };
    node.port.onmessage = (e) => {
      const d = e.data;
      if (d instanceof Float32Array) { S.live = d; S.uiDirty = true; return; }
      if (d.type === 'ready') { clearTimeout(timer); resolve(node); }
      else if (d.type === 'error') { clearTimeout(timer); node.port.onmessage = null; reject(new Error(d.message)); }
    };
  });
}

async function buildGraph(ctx) {
  await ctx.audioWorklet.addModule(WORKLET_URL);
  const module = await S.modPromise;
  let node;
  try {
    node = await createNode(ctx, module);                 // WebAssembly.Module is structured-cloneable
  } catch (e) {
    node = await createNode(ctx, S.bytes.slice(0));       // fallback: raw bytes
  }
  const an = ctx.createAnalyser();
  an.fftSize = 2048; an.smoothingTimeConstant = 0.35; an.minDecibels = -100; an.maxDecibels = -30;
  node.connect(an);
  an.connect(ctx.destination);
  S.node = node; S.analyser = an;
  specReset();
  // bring the new synth to the current settings (it starts silent and fades in over the Fade time)
  if (S.activePreset != null) {
    post({ t: 'preset', i: S.activePreset, inten: S.intensity, fade: S.fade });
    // output-stage macros are not part of a preset: send the shadow's values (they may have been edited while stopped)
    for (const n of ['Muffle', 'ShelterDetail', 'StereoWidth', 'Master']) {
      const i = S.meta.macroIndex[n];
      post({ t: 'macro', i, v: X().storm_get_macro_target(S.h, i) });
    }
  } else post({ t: 'deser', s: currentSettings(), g: Math.min(S.fade, 1.5) });
}

async function start() {
  if (S.state === 'starting' || !S.ready) return;
  clearTimeout(S.stopTimer);
  S.want = true;
  setState('starting');
  try {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) throw new Error('This browser has no Web Audio support.');
    if (!S.ctx) {
      S.ctx = new AC({ latencyHint: 'interactive' });
      S.ctx.addEventListener('statechange', onCtxState);
    }
    const ctx = S.ctx;
    // iOS: play even when the ringer switch is on silent. Must be set before audio starts.
    try { if (navigator.audioSession) navigator.audioSession.type = 'playback'; } catch (e) { /* ignore */ }
    const resumed = ctx.resume();                         // inside the user gesture (iOS/Safari requirement)
    resumed.catch(() => {});
    if (!ctx.audioWorklet) throw new Error('AudioWorklet is unavailable. Use a current browser on an https:// page.');
    if (!S.node) await buildGraph(ctx);
    await resumed;
    if (ctx.state !== 'running') await ctx.resume();
    if (!S.want) return;
    post({ t: 'duck', a: 0, s: 0.3 });
    post({ t: 'telemetry', on: !document.hidden });
    setState('playing');
  } catch (e) {
    console.error(e);
    S.want = false;
    setState('idle');
    toast('Could not start audio: ' + (e && e.message ? e.message : e), 5000);
  }
}

function stop() {
  S.want = false;
  setState('idle');
  post({ t: 'duck', a: 1, s: 0.1 });
  clearTimeout(S.stopTimer);
  S.stopTimer = setTimeout(() => {
    if (!S.want && S.ctx && S.ctx.state === 'running') S.ctx.suspend().catch(() => {});
  }, 500);
}

async function resumeAfterInterruption() {
  if (S.state === 'starting') return;
  const ctx = S.ctx;
  setState('starting');
  try {
    // a single resume() (still inside the tap gesture) raced against a timeout
    await Promise.race([ctx.resume(), new Promise((r) => setTimeout(r, 1500))]);
  } catch (e) { /* treated as failure below */ }
  if (ctx.state === 'running' && S.want) {
    post({ t: 'duck', a: 0, s: 0.3 });
    post({ t: 'telemetry', on: !document.hidden });
    setState('playing');
    return;
  }
  // The context cannot be revived (some iOS cases). Drop it and wait for a fresh tap: a new AudioContext
  // created outside a user gesture would stay suspended.
  try { ctx.close(); } catch (e) { /* ignore */ }
  ctx.removeEventListener('statechange', onCtxState);
  S.ctx = null; S.node = null; S.analyser = null;
  S.want = false;
  setState('idle');
  toast('Audio could not resume. Tap Play to restart.', 4000);
}

function onCtxState() {
  if (!S.ctx) return;
  const st = S.ctx.state;
  if (S.want && S.state === 'playing' && st !== 'running') {
    setState('interrupted');
  } else if (S.want && S.state === 'interrupted' && st === 'running') {
    post({ t: 'duck', a: 0, s: 0.3 });
    setState('playing');
  }
}

function togglePlay() {
  if (S.state === 'playing') stop();
  else if (S.state === 'interrupted') resumeAfterInterruption();
  else if (S.state === 'idle') start();
}

// ---------------------------------------------------------------- sliders
const held = new Set();               // keys of sliders the pointer is on
const busyUntil = new Map();          // key -> time until which live values must not move the slider
const pending = new Map();           // key -> [kind, index, value], flushed once per animation frame
let flushQueued = false;
const isBusy = (key) => held.has(key) || performance.now() < (busyUntil.get(key) || 0);

function flush() {
  flushQueued = false;
  for (const [kind, i, v] of pending.values()) (kind === 'm' ? ctlMacro : ctlParam)(i, v);
  pending.clear();
}
function queue(key, kind, i, v) {
  pending.set(key, [kind, i, v]);
  if (!flushQueued) { flushQueued = true; requestAnimationFrame(flush); }
}
function release() {
  const until = performance.now() + 300;
  for (const k of held) busyUntil.set(k, until);
  held.clear();
}
addEventListener('pointerup', release, true);
addEventListener('pointercancel', release, true);

// meta: {min,max,curve?}; format(v) -> string. Returns { el, setValue }
function makeSlider({ key, id, label, desc, meta, format, onValue }) {
  const el = document.createElement('div');
  el.className = 'ctl';
  const row = document.createElement('div'); row.className = 'row';
  const lab = document.createElement('label'); lab.htmlFor = id; lab.textContent = label;
  const out = document.createElement('output'); out.htmlFor = id; out.id = id + '-out';
  row.append(lab, out);
  const input = document.createElement('input');
  input.type = 'range'; input.id = id; input.min = 0; input.max = 1000; input.step = 5; input.value = 0;
  el.append(row, input);
  if (desc) {
    const p = document.createElement('p'); p.className = 'desc'; p.id = id + '-desc'; p.textContent = desc;
    el.append(p); input.setAttribute('aria-describedby', p.id);
    el.title = desc;
  }
  const ui = { el, input, out, meta, format, key, lastPos: -1, lastTxt: '' };
  ui.show = (v) => {
    const t = valueToT(meta, v), pos = Math.round(t * 1000);
    if (pos !== ui.lastPos) { ui.lastPos = pos; input.value = pos; input.style.setProperty('--fill', (pos / 10) + '%'); }
    const txt = format(v);
    if (txt !== ui.lastTxt) { ui.lastTxt = txt; out.textContent = txt; input.setAttribute('aria-valuetext', txt); }
  };
  input.addEventListener('pointerdown', () => held.add(key));
  input.addEventListener('input', () => {
    busyUntil.set(key, performance.now() + 300);
    const v = tToValue(meta, input.value / 1000);
    ui.show(v);
    onValue(v);
  });
  return ui;
}

function buildMacroSections(meta) {
  const groups = [];
  const byName = new Map();
  for (const m of meta.macros) {
    if (!byName.has(m.group)) { const g = { name: m.group, items: [] }; byName.set(m.group, g); groups.push(g); }
    byName.get(m.group).items.push(m);
  }
  const host = $('sections');
  const narrow = matchMedia('(max-width: 879px)').matches;
  for (const g of groups) {
    const d = document.createElement('details');
    d.className = 'card'; d.dataset.group = g.name;
    d.open = !narrow || g.name === 'Rain';
    const sum = document.createElement('summary');
    sum.innerHTML = '<span></span>'; sum.firstChild.textContent = g.name;
    d.append(sum);
    for (const m of g.items) {
      const ui = makeSlider({
        key: 'm' + m.index, id: 'm-' + m.name, label: m.label, meta: m,
        format: (v) => formatMacro(m, v), onValue: (v) => queue('m' + m.index, 'm', m.index, v),
      });
      macroUi[m.index] = ui;
      d.append(ui.el);
    }
    if (g.name === 'Thunder') d.append(buildPad());
    d.addEventListener('toggle', () => { S.uiDirty = true; });
    host.append(d);
  }
}

function buildAdvanced(meta) {
  const body = $('advanced-body');
  const groups = [];
  const byName = new Map();
  for (const p of meta.params) {
    if (!byName.has(p.group)) { const g = { name: p.group, items: [] }; byName.set(p.group, g); groups.push(g); }
    byName.get(p.group).items.push(p);
  }
  for (const g of groups) {
    const sec = document.createElement('div'); sec.className = 'adv-group';
    const h = document.createElement('h4'); h.textContent = g.name; sec.append(h);
    for (const p of g.items) {
      const ui = makeSlider({
        key: 'p' + p.index, id: 'p-' + p.name, label: splitCamel(p.name), desc: p.desc, meta: p,
        format: (v) => formatParam(p, v), onValue: (v) => queue('p' + p.index, 'p', p.index, v),
      });
      ui.el.title = p.name + ': ' + p.desc;
      paramUi[p.index] = ui;
      sec.append(ui.el);
    }
    body.append(sec);
  }
  $('advanced').addEventListener('toggle', () => { S.uiDirty = true; });
}

function syncUI() {
  const live = playing() && S.live && S.live.length >= HEAD + S.nMacros + S.meta.params.length ? S.live : null;
  const x = X();
  for (const ui of macroUi) {
    if (!ui || ui.el.parentElement.open === false || isBusy(ui.key)) continue;
    const i = ui.meta.index;
    ui.show(live ? live[HEAD + i] : x.storm_get_macro_target(S.h, i));
  }
  if ($('advanced').open) {
    for (const ui of paramUi) {
      if (!ui || isBusy(ui.key)) continue;
      const i = ui.meta.index;
      ui.show(live ? live[HEAD + S.nMacros + i] : x.storm_get_param_target(S.h, i));
    }
  }
}

// ---------------------------------------------------------------- presets
function buildChips(meta) {
  const host = $('chips');
  for (const p of meta.presets) {
    if (p.name === 'Clear') continue;
    const b = document.createElement('button');
    b.type = 'button'; b.className = 'chip'; b.textContent = splitCamel(p.name);
    b.title = p.desc; b.dataset.preset = p.index; b.setAttribute('aria-pressed', 'false');
    b.addEventListener('click', () => {
      ctlPreset(p.index, 1);
      if (S.state === 'idle') start();
    });
    host.append(b);
  }
}
function refreshChips() {
  for (const b of $('chips').children) {
    b.setAttribute('aria-pressed', String(S.activePreset != null && Number(b.dataset.preset) === S.activePreset));
  }
}

// ---------------------------------------------------------------- thunder pad
const pad = { x: 0.5, y: 0.5, el: null, cur: null, out: null };
function buildPad() {
  const wrap = document.createElement('div'); wrap.className = 'pad-wrap';
  const row = document.createElement('div'); row.className = 'row';
  const lab = document.createElement('span'); lab.className = 'lbl'; lab.id = 'pad-lbl'; lab.textContent = 'Thunder pad';
  const out = document.createElement('output'); out.id = 'pad-out';
  row.append(lab, out);
  const el = document.createElement('div');
  el.className = 'pad'; el.tabIndex = 0; el.setAttribute('role', 'group');
  el.setAttribute('aria-labelledby', 'pad-lbl'); el.setAttribute('aria-describedby', 'pad-hint');
  el.innerHTML = '<span class="lbl l-top">far</span><span class="lbl l-bot">near</span><span class="lbl l-left">L</span><span class="lbl l-right">R</span><i class="cur"></i>';
  const hint = document.createElement('p'); hint.className = 'desc'; hint.id = 'pad-hint'; hint.style.marginTop = '6px';
  hint.textContent = 'Click or tap to trigger a roll: left to right pans, top to bottom goes from far to near. Keyboard: arrow keys move the cursor, Enter fires.';
  wrap.append(row, el, hint);
  pad.el = el; pad.cur = el.querySelector('.cur'); pad.out = out;
  el.addEventListener('click', (e) => {
    const r = el.getBoundingClientRect();
    pad.x = clamp((e.clientX - r.left) / r.width, 0, 1);
    pad.y = clamp((e.clientY - r.top) / r.height, 0, 1);
    el.classList.add('has-cursor');
    fireThunder();
  });
  el.addEventListener('keydown', (e) => {
    const step = e.shiftKey ? 0.25 : 0.1;
    let used = true;
    if (e.key === 'ArrowLeft') pad.x = clamp(pad.x - step, 0, 1);
    else if (e.key === 'ArrowRight') pad.x = clamp(pad.x + step, 0, 1);
    else if (e.key === 'ArrowUp') pad.y = clamp(pad.y - step, 0, 1);
    else if (e.key === 'ArrowDown') pad.y = clamp(pad.y + step, 0, 1);
    else if (e.key === 'Enter' || e.key === ' ') { fireThunder(); }
    else used = false;
    if (used) { e.preventDefault(); e.stopPropagation(); updatePad(); }
  });
  updatePad();
  return wrap;
}
function updatePad() {
  pad.cur.style.left = pad.x * 100 + '%'; pad.cur.style.top = pad.y * 100 + '%';
  const pan = pad.x * 2 - 1, dist = 1 - pad.y;
  pad.out.textContent = (Math.abs(pan) < 0.05 ? 'centre' : (pan < 0 ? 'L ' : 'R ') + Math.round(Math.abs(pan) * 100) + '%') + ' · ' + Math.round(dist * 100) + '% far';
}
async function fireThunder() {
  updatePad();
  const pan = pad.x * 2 - 1, dist = 1 - pad.y;
  const rip = document.createElement('i'); rip.className = 'ripple';
  rip.style.left = pad.x * 100 + '%'; rip.style.top = pad.y * 100 + '%';
  if (pad.el.querySelectorAll('.ripple').length < 6) { pad.el.append(rip); setTimeout(() => rip.remove(), 1200); }
  if (!REDUCED.matches) {
    const f = $('flash');
    f.style.opacity = String(0.12 + 0.5 * (1 - dist));
    f.classList.add('on');
    setTimeout(() => { f.classList.remove('on'); f.style.opacity = ''; }, 70);
  }
  if (S.state === 'idle') await start();
  if (playing()) post({ t: 'thunder', d: dist, p: pan });
}

// ---------------------------------------------------------------- spectrogram (AnalyserNode, log frequency, scrolling)
const spec = { cv: $('spec'), c: null, w: 0, h: 0, bins: null, data: null, col: null, lut: null, last: 0 };
(function initSpec() {
  const lut = new Uint8ClampedArray(256 * 4);
  const stops = [[0, 6, 13, 19], [70, 18, 48, 82], [140, 38, 120, 158], [205, 150, 220, 235], [255, 255, 255, 255]];
  for (let v = 0; v < 256; v++) {
    let k = 0; while (k < stops.length - 2 && v > stops[k + 1][0]) k++;
    const a = stops[k], b = stops[k + 1], f = (v - a[0]) / (b[0] - a[0]);
    for (let c = 0; c < 3; c++) lut[v * 4 + c] = a[c + 1] + (b[c + 1] - a[c + 1]) * f;
    lut[v * 4 + 3] = 255;
  }
  spec.lut = lut;
  spec.c = spec.cv.getContext('2d', { alpha: false });
})();
function specResize() {
  const r = spec.cv.getBoundingClientRect();
  const w = Math.max(64, Math.round(r.width)), h = Math.max(32, Math.round(r.height));
  if (w === spec.w && h === spec.h) return;
  spec.w = spec.cv.width = w; spec.h = spec.cv.height = h;
  spec.c.fillStyle = '#060d13'; spec.c.fillRect(0, 0, w, h);
  spec.col = spec.c.createImageData(1, h);
  specReset();
}
function specReset() {
  if (!S.analyser || !spec.h) return;
  const n = S.analyser.frequencyBinCount, nyq = S.ctx.sampleRate / 2;
  spec.data = new Uint8Array(n);
  spec.bins = new Float32Array(spec.h);
  const fMin = 40, fMax = Math.min(16000, nyq * 0.98);
  for (let y = 0; y < spec.h; y++) {
    const f = fMax * Math.pow(fMin / fMax, y / (spec.h - 1));   // row 0 = top = high frequency
    spec.bins[y] = Math.min(n - 2, f / nyq * (n - 1));
  }
}
function drawSpec(now) {
  if (!playing() || !S.analyser || !spec.bins || now - spec.last < 32) return;
  spec.last = now;
  const { c, w, h, data, bins, lut, col } = spec;
  S.analyser.getByteFrequencyData(data);
  c.drawImage(spec.cv, -1, 0);
  const px = col.data;
  for (let y = 0; y < h; y++) {
    const b = bins[y], i = b | 0, f = b - i;
    const v = (data[i] * (1 - f) + data[i + 1] * f) | 0, o = y * 4, l = v * 4;
    px[o] = lut[l]; px[o + 1] = lut[l + 1]; px[o + 2] = lut[l + 2]; px[o + 3] = 255;
  }
  c.putImageData(col, w - 1, 0);
}

// ---------------------------------------------------------------- weather animation (cheap canvas particles)
const W = { cv: $('sky'), c: null, w: 0, h: 0, dpr: 1, t: 0, scale: 1,
  rain: null, snow: null, sand: null, nRain: 0, nSnow: 0, nSand: 0 };
W.c = W.cv.getContext('2d');
const MAXR = 150, MAXS = 70, MAXD = 70;
function mkPool(n) { return { x: new Float32Array(n), y: new Float32Array(n), s: new Float32Array(n) }; }
W.rain = mkPool(MAXR); W.snow = mkPool(MAXS); W.sand = mkPool(MAXD);
function skyResize() {
  const r = W.cv.getBoundingClientRect();
  W.dpr = Math.min(2, window.devicePixelRatio || 1);
  W.w = Math.max(1, Math.round(r.width)); W.h = Math.max(1, Math.round(r.height));
  W.cv.width = Math.round(W.w * W.dpr); W.cv.height = Math.round(W.h * W.dpr);
  W.scale = W.w < 500 ? 0.65 : 1;
  for (const p of [W.rain, W.snow, W.sand]) for (let i = 0; i < p.x.length; i++) { p.x[i] = Math.random() * W.w; p.y[i] = Math.random() * W.h; p.s[i] = Math.random(); }
}
function val(i) {   // live macro value if playing, else shadow target
  if (playing() && S.live) return S.live[HEAD + i];
  return X().storm_get_macro_target(S.h, i);
}
function drawSky(dt) {
  const c = W.c, w = W.w, h = W.h;
  c.setTransform(W.dpr, 0, 0, W.dpr, 0, 0);
  c.clearRect(0, 0, w, h);
  if (REDUCED.matches) return;
  W.t += dt;
  const mi = S.meta.macroIndex;
  const wind = val(mi.WindSpeed), sandAmt = val(mi.SandGrit), hush = val(mi.SnowHush), surf = val(mi.Surf);
  // The library derives RainIntensity from the shared noise bed, so sand and snow presets also report some
  // "rain". Draw streaks only to the extent that sand or snow is not the dominant layer.
  const rain = val(mi.RainIntensity) * (1 - clamp(Math.max(hush, sandAmt) * 1.3, 0, 1));
  const snowAmt = hush;
  const approach = (cur, target) => (cur < target ? Math.min(target, cur + 2) : Math.max(target, cur - 2));
  W.nRain = approach(W.nRain, Math.round(rain * MAXR * W.scale));
  W.nSnow = approach(W.nSnow, Math.round(snowAmt * MAXS * W.scale));
  W.nSand = approach(W.nSand, Math.round(sandAmt * MAXD * W.scale));
  const slant = wind * 1.1;
  // rain: slanted streaks, one stroke call
  if (W.nRain > 0) {
    c.strokeStyle = 'rgba(190,222,240,.55)'; c.lineWidth = 1.2; c.beginPath();
    const { x, y, s } = W.rain;
    for (let i = 0; i < W.nRain; i++) {
      const sp = 480 + s[i] * 420, vx = sp * slant, len = 0.03;
      y[i] += sp * dt; x[i] += vx * dt;
      if (y[i] > h || x[i] > w + 20) { y[i] = -10 - Math.random() * 30; x[i] = Math.random() * (w + h * slant) - h * slant; s[i] = Math.random(); }
      c.moveTo(x[i], y[i]); c.lineTo(x[i] - vx * len, y[i] - sp * len);
    }
    c.stroke();
  }
  // snow: slow flakes with sway
  if (W.nSnow > 0) {
    c.fillStyle = 'rgba(244,248,252,.8)';
    const { x, y, s } = W.snow;
    for (let i = 0; i < W.nSnow; i++) {
      y[i] += (16 + s[i] * 26) * dt;
      x[i] += (wind * 70 + Math.sin(W.t * 0.9 + s[i] * 40) * 14) * dt;
      if (y[i] > h) { y[i] = -4; x[i] = Math.random() * w; s[i] = Math.random(); }
      if (x[i] > w + 4) x[i] = -4;
      const z = 1.3 + s[i] * 1.8;
      c.fillRect(x[i], y[i], z, z);
    }
  }
  // sand: fast horizontal streaks
  if (W.nSand > 0) {
    c.strokeStyle = 'rgba(214,182,130,.6)'; c.lineWidth = 1; c.beginPath();
    const { x, y, s } = W.sand;
    for (let i = 0; i < W.nSand; i++) {
      const sp = 200 + s[i] * 340 + wind * 200;
      x[i] += sp * dt; y[i] += 10 * dt;
      if (x[i] > w + 12) { x[i] = -12; y[i] = Math.random() * h; s[i] = Math.random(); }
      c.moveTo(x[i], y[i]); c.lineTo(x[i] - 5 - s[i] * 9, y[i] - 1);
    }
    c.stroke();
  }
  // surf: a slow swell along the bottom edge
  if (surf > 0.03) {
    const amp = 2 + surf * 9, base = h - 6 - surf * 12;
    c.fillStyle = 'rgba(120,190,215,' + (0.12 + surf * 0.2).toFixed(3) + ')';
    c.beginPath(); c.moveTo(0, h);
    for (let x = 0; x <= w; x += 12) c.lineTo(x, base + Math.sin(x * 0.022 + W.t * 0.9) * amp + Math.sin(x * 0.007 - W.t * 0.5) * amp);
    c.lineTo(w, h); c.closePath(); c.fill();
  }
}

// ---------------------------------------------------------------- meters + main loop
const meter = { l: $('meter-l'), r: $('meter-r'), vl: 0, vr: 0 };
const dbToUnit = (a) => (a < 1e-4 ? 0 : clamp((20 * Math.log10(a) + 54) / 54, 0, 1));
function drawMeters() {
  let tl = 0, tr = 0;
  if (playing() && S.live) { tl = dbToUnit(S.live[0]); tr = dbToUnit(S.live[1]); }
  meter.vl = tl > meter.vl ? tl : meter.vl * 0.9 + tl * 0.1;
  meter.vr = tr > meter.vr ? tr : meter.vr * 0.9 + tr * 0.1;
  meter.l.style.transform = 'scaleX(' + meter.vl.toFixed(3) + ')';
  meter.r.style.transform = 'scaleX(' + meter.vr.toFixed(3) + ')';
}

let looping = false, lastT = 0;
function frame(t) {
  if (document.hidden) { looping = false; return; }
  const dt = Math.min(0.05, (t - lastT) / 1000 || 0.016);
  lastT = t;
  if (S.uiDirty) { S.uiDirty = false; syncUI(); }
  drawMeters();
  drawSpec(t);
  drawSky(dt);
  requestAnimationFrame(frame);
}
function startLoop() { if (!looping && !document.hidden) { looping = true; lastT = performance.now(); requestAnimationFrame(frame); } }

document.addEventListener('visibilitychange', () => {
  post({ t: 'telemetry', on: !document.hidden });
  if (!document.hidden) {
    S.uiDirty = true; startLoop();
    // iOS can pause the context while the page was in the background
    if (S.want && S.ctx && S.ctx.state !== 'running' && S.state === 'playing') setState('interrupted');
  }
});

// ---------------------------------------------------------------- share / export
async function copyText(text) {
  try { await navigator.clipboard.writeText(text); return true; } catch (e) { /* fall back below */ }
  try {
    const ta = document.createElement('textarea');
    ta.value = text; ta.setAttribute('readonly', ''); ta.style.cssText = 'position:fixed;left:-999px;top:0;opacity:0';
    document.body.append(ta); ta.select(); ta.setSelectionRange(0, text.length);
    const ok = document.execCommand('copy'); ta.remove();
    return ok;
  } catch (e) { return false; }
}
$('copy-cpp').addEventListener('click', async () => {
  const text = toCpp(currentSettings(), currentLabel());
  toast(await copyText(text) ? 'C++ copied' : 'Copy failed. Your browser blocked clipboard access.');
});
$('copy-link').addEventListener('click', async () => {
  history.replaceState(null, '', '#s=' + currentSettings());
  toast(await copyText(location.href) ? 'Link copied' : 'Link is in the address bar (copy blocked).');
});

let wavBusy = false;
$('wav').addEventListener('click', () => {
  if (wavBusy) return;
  wavBusy = true;
  const btn = $('wav'), label = $('wav-label');
  btn.disabled = true; label.textContent = 'Rendering 0%';
  const name = 'stormsynth-' + currentLabel().toLowerCase() + '-' + WAV_SECONDS + 's.wav';
  const job = { settings: currentSettings(), seconds: WAV_SECONDS, sampleRate: WAV_RATE };
  let worker;
  const done = (msg) => {
    wavBusy = false; btn.disabled = false; label.textContent = 'Download ' + WAV_SECONDS + ' s WAV';
    if (worker) worker.terminate();
    if (msg) toast(msg, 4000);
  };
  try {
    worker = new Worker(WORKER_URL, { type: 'module' });
  } catch (e) { done('Cannot start the render worker in this browser.'); return; }
  worker.onerror = () => done('The render worker failed to load.');
  worker.onmessage = (e) => {
    const d = e.data;
    if (d.type === 'progress') label.textContent = 'Rendering ' + Math.round(d.value * 100) + '%';
    else if (d.type === 'error') done('Render failed: ' + d.message);
    else if (d.type === 'done') {
      const url = URL.createObjectURL(new Blob([d.wav], { type: 'audio/wav' }));
      const a = document.createElement('a');
      a.href = url; a.download = name; document.body.append(a); a.click(); a.remove();
      setTimeout(() => URL.revokeObjectURL(url), 20000);
      done('WAV ready (' + (d.wav.byteLength / 1048576).toFixed(1) + ' MB)');
    }
  };
  try { worker.postMessage({ wasm: S.module, ...job }); }
  catch (e) { worker.postMessage({ wasm: S.bytes.slice(0), ...job }); }
});

// ---------------------------------------------------------------- hash
function applyHash(initial) {
  const hs = parseHash(location.hash);
  const meta = S.meta;
  if (hs && hs.kind === 'preset') {
    const i = S.eng.presetFromName(hs.name);
    if (i > 0) { ctlPreset(i, hs.intensity); return true; }   // 0 is Clear: not offered
  } else if (hs && hs.kind === 'settings') {
    if (ctlSettings(hs.settings)) return true;
  }
  if (initial) {
    const i = meta.presets.find((p) => p.name === 'LightRain').index;
    ctlPreset(i, 1);
  }
  return false;
}
addEventListener('hashchange', () => { if (S.ready) applyHash(false); });

// ---------------------------------------------------------------- misc UI
function initTheme() {
  const root = document.documentElement, mq = matchMedia('(prefers-color-scheme: dark)');
  const eff = () => root.dataset.theme || (mq.matches ? 'dark' : 'light');
  const upd = () => {
    const next = eff() === 'dark' ? 'Light' : 'Dark';
    $('theme-label').textContent = next;
    $('theme').setAttribute('aria-label', 'Switch to ' + next.toLowerCase() + ' theme');
  };
  $('theme').addEventListener('click', () => {
    const next = eff() === 'dark' ? 'light' : 'dark';
    root.dataset.theme = next;
    try { localStorage.setItem('stormsynth-theme', next); } catch (e) { /* ignore */ }
    upd();
  });
  mq.addEventListener('change', upd);
  upd();
}

function initFade() {
  const f = $('fade');
  const upd = () => { S.fade = Number(f.value); $('fade-out').textContent = S.fade.toFixed(1) + ' s'; f.style.setProperty('--fill', (S.fade / 10 * 100) + '%'); f.setAttribute('aria-valuetext', S.fade.toFixed(1) + ' seconds'); };
  f.addEventListener('input', upd);
  upd();
}

function initDockHeight() {
  const dock = $('dock'), mq = matchMedia('(max-width: 879px)');
  const upd = () => document.documentElement.style.setProperty('--dock-h', mq.matches ? dock.offsetHeight + 'px' : '0px');
  new ResizeObserver(upd).observe(dock);
  mq.addEventListener('change', upd);
  upd();
}

addEventListener('keydown', (e) => {
  if (e.code !== 'Space' || e.repeat || e.ctrlKey || e.metaKey || e.altKey) return;
  if (e.target.closest && e.target.closest('button, a, input, select, textarea, summary, [tabindex], [contenteditable]')) return;
  e.preventDefault();
  togglePlay();
});

// ---------------------------------------------------------------- boot
async function boot() {
  initTheme();
  initFade();
  $('play').addEventListener('click', togglePlay);
  S.modPromise = loadModule();
  S.modPromise.catch((e) => fatal(String((e && e.message) || e)));
  const module = await S.modPromise;
  S.eng = new Engine(module);
  S.h = S.eng.create(48000, SEED);
  S.meta = S.eng.metadata();
  S.nMacros = S.meta.macros.length;
  S.meta.macroIndex = {};
  for (const m of S.meta.macros) S.meta.macroIndex[m.name] = m.index;
  buildChips(S.meta);
  buildMacroSections(S.meta);
  buildAdvanced(S.meta);
  initDockHeight();
  specResize(); skyResize();
  let rt = 0;
  new ResizeObserver(() => { clearTimeout(rt); rt = setTimeout(() => { specResize(); skyResize(); }, 100); }).observe($('sky-wrap'));
  S.ready = true;
  applyHash(true);
  setState('idle');
  syncUI();                       // show the initial values even if the tab is hidden (no rAF yet)
  S.uiDirty = false;
  $('play').disabled = false;
  startLoop();
}
boot().catch((e) => { console.error(e); fatal('stormsynth could not start: ' + ((e && e.message) || e)); });
