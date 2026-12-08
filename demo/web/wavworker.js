// wavworker.js - renders N seconds of the given settings offline and returns a 16-bit stereo WAV.
// Runs in its own instance of the wasm module, so it never touches the live synth. Same seed every time, so
// the same settings string always gives the same file.
import { Engine, renderOffline, encodeWav16 } from './engine.js';

self.onmessage = (e) => {
  const { wasm, settings, seconds, sampleRate } = e.data;
  try {
    const eng = new Engine(wasm);
    let last = -1;
    const pcm = renderOffline(eng, settings, seconds, sampleRate, (p) => {
      const pct = Math.floor(p * 100);
      if (pct !== last) { last = pct; self.postMessage({ type: 'progress', value: p }); }
    });
    const wav = encodeWav16(pcm, sampleRate, 2);
    self.postMessage({ type: 'done', wav }, [wav]);
  } catch (err) {
    self.postMessage({ type: 'error', message: String((err && err.message) || err) });
  }
};
