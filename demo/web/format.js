// format.js - pure helpers (no DOM): slider curves, value formatting, URL hash parsing, "Copy as C++" text.

const clamp01 = (t) => (t < 0 ? 0 : t > 1 ? 1 : t);

// "HeavyStorm" -> "Heavy Storm", "BedHP" -> "Bed HP"
export function splitCamel(name) {
  return name.replace(/([a-z0-9])([A-Z])/g, '$1 $2').replace(/([A-Z]+)([A-Z][a-z])/g, '$1 $2');
}
export const sentence = (s) => { const t = splitCamel(s).toLowerCase(); return t.charAt(0).toUpperCase() + t.slice(1); };

// ---------------------------------------------------------------- slider position (0..1) <-> value
// curve: 0 linear, 1 log, 2 gain (cubic slider, shown in dB). Log params whose minimum is 0 (rates) use
// max/1000 as the lowest non-zero value and position 0 means exactly "off".
const logFloor = (p) => (p.min > 0 ? p.min : p.max / 1000);

export function valueToT(p, v) {
  if (p.curve === 2) return clamp01(Math.cbrt(Math.max(0, (v - p.min) / (p.max - p.min))));
  if (p.curve === 1) {
    if (p.min <= 0 && v <= 0) return 0;
    const f = logFloor(p);
    return clamp01(Math.log(Math.max(v, f) / f) / Math.log(p.max / f));
  }
  return clamp01((v - p.min) / (p.max - p.min));
}
export function tToValue(p, t) {
  t = clamp01(t);
  if (p.curve === 2) return p.min + (p.max - p.min) * t * t * t;
  if (p.curve === 1) {
    if (p.min <= 0 && t <= 0) return 0;
    const f = logFloor(p);
    return f * Math.pow(p.max / f, t);
  }
  return p.min + (p.max - p.min) * t;
}

// ---------------------------------------------------------------- display
const sig = (v) => (v >= 100 ? String(Math.round(v)) : v >= 10 ? v.toFixed(1) : v.toFixed(2));

const MACRO_TIMES = new Set(['StereoWidth', 'ShelterDetail', 'Master']);
export function formatMacro(m, v) {
  if (m.unit === '/min') return v < 0.05 ? 'off' : v.toFixed(1) + ' /min';
  if (MACRO_TIMES.has(m.name)) return v.toFixed(2) + '×';
  return Math.round(((v - m.min) / (m.max - m.min)) * 100) + '%';
}

export function formatParam(p, v) {
  if (p.curve === 2) {
    if (v < 1e-5) return 'off';
    return (20 * Math.log10(v)).toFixed(1).replace('-', '−') + ' dB';
  }
  switch (p.unit) {
    case 'Hz': return v >= 1000 ? (v / 1000).toFixed(2) + ' kHz' : sig(v) + ' Hz';
    case 's': return v < 1 ? (v * 1000).toFixed(v < 0.01 ? 2 : 1) + ' ms' : v.toFixed(2) + ' s';
    case '/s': case '/min': return v <= 0 ? 'off' : sig(v) + ' ' + p.unit;
    default: return v.toFixed(2);
  }
}

// ---------------------------------------------------------------- URL hash
// #p=Name[&i=0.8]  or  #s=v1,BedGain:0.7,...   Anything else: null.
const SETTINGS_RE = /^v1(,[A-Za-z0-9]+:[-+0-9.eE]+)*$/;
export function parseHash(hash) {
  const h = String(hash || '').replace(/^#/, '');
  if (h.startsWith('p=')) {
    const parts = h.slice(2).split('&');
    if (!/^[A-Za-z0-9_-]{1,31}$/.test(parts[0])) return null;
    let intensity = 1;
    for (const q of parts.slice(1)) {
      if (q.startsWith('i=')) {
        const v = Number(q.slice(2));
        if (!Number.isFinite(v)) return null;
        intensity = Math.min(1, Math.max(0, v));
      }
    }
    return { kind: 'preset', name: parts[0], intensity };
  }
  if (h.startsWith('s=')) {
    const s = h.slice(2);
    return SETTINGS_RE.test(s) ? { kind: 'settings', settings: s } : null;
  }
  return null;
}

// ---------------------------------------------------------------- Copy as C++
const OUTPUT_CALLS = { Muffle: 'setMuffle', ShelterDetail: 'setShelterDetail', StereoWidth: 'setStereoWidth', Master: 'setMasterGain' };
const cppFloat = (s) => (/[.eE]/.test(s) ? s : s + '.0') + 'f';

export function toCpp(settings, label) {
  const lines = ['// stormsynth settings: ' + label, 'synth.deserialize("' + settings + '");'];
  const items = settings.split(',').slice(1).map((kv) => kv.split(':'));
  if (items.length) {
    lines.push('// Equivalent individual calls (every parameter not listed is at its default):');
    for (const [k, v] of items) {
      lines.push(OUTPUT_CALLS[k]
        ? '// synth.' + OUTPUT_CALLS[k] + '(' + cppFloat(v) + ');'
        : '// synth.setParam(storm::Param::' + k + ', ' + cppFloat(v) + ');');
    }
  }
  return lines.join('\n') + '\n';
}
