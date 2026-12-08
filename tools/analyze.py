#!/usr/bin/env python3
"""stormsynth loudness analyzer.

Measures, per preset: integrated loudness (LUFS, ITU-R BS.1770-4 with the -70 LUFS absolute and -10 LU relative
gates), sample peak (dBFS) and spectral centroid (Hz).

Usage
  python tools/analyze.py                         render 12 seeds per preset with build/**/offline_render, print the table
  (--seeds K, --seconds N, --sets S to measure the spread of the reported value between independent seed sets)
  python tools/analyze.py path/to/offline_render  ... using that executable
  python tools/analyze.py path/to/wav_dir         analyse every *.wav in a directory (name = preset name)
  python tools/analyze.py --check tests/loudness_table.json --tolerance 1.0    exit 1 if any LUFS drifted
  python tools/analyze.py --write-table [tests/loudness_table.json]            regenerate the table

Only numpy is required. If scipy is installed it is used for the K-weighting filter; otherwise the filter is
applied by FFT convolution with the filters' (truncated) impulse response.
"""
import argparse
import glob
import json
import os
import struct
import subprocess
import sys
import tempfile

import numpy as np

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_TABLE = os.path.join(REPO, "tests", "loudness_table.json")

# ---------------------------------------------------------------------------------------------- WAV reading


def read_wav(path):
    """Returns (float64 array of shape (frames, channels) in [-1, 1], sample_rate). PCM 8/16/24/32 and float."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("%s: not a RIFF/WAVE file" % path)
    pos, fmt, raw = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, rate, _, _, bits = struct.unpack("<HHIIHH", body[:16])
            if tag == 0xFFFE and len(body) >= 26:           # WAVE_FORMAT_EXTENSIBLE: real tag in the sub-format
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, ch, rate, bits)
        elif cid == b"data":
            raw = body
            break
        pos += 8 + size + (size & 1)
    if fmt is None or raw is None:
        raise ValueError("%s: missing fmt or data chunk" % path)
    tag, ch, rate, bits = fmt
    if tag == 3 and bits == 32:
        x = np.frombuffer(raw, dtype="<f4").astype(np.float64)
    elif tag == 3 and bits == 64:
        x = np.frombuffer(raw, dtype="<f8")
    elif tag == 1 and bits == 16:
        x = np.frombuffer(raw, dtype="<i2").astype(np.float64) / 32768.0
    elif tag == 1 and bits == 24:
        b = np.frombuffer(raw[:len(raw) // 3 * 3], dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        v = np.where(v & 0x800000, v - 0x1000000, v)
        x = v.astype(np.float64) / 8388608.0
    elif tag == 1 and bits == 32:
        x = np.frombuffer(raw, dtype="<i4").astype(np.float64) / 2147483648.0
    elif tag == 1 and bits == 8:
        x = (np.frombuffer(raw, dtype=np.uint8).astype(np.float64) - 128.0) / 128.0
    else:
        raise ValueError("%s: unsupported WAV format tag=%d bits=%d" % (path, tag, bits))
    n = len(x) // ch * ch
    return x[:n].reshape(-1, ch), rate

# ---------------------------------------------------------------------------------------------- K-weighting


def k_weight_coeffs(fs):
    """BS.1770-4 pre-filter (stage 1 high shelf, stage 2 RLB high-pass) as ((b1, a1), (b2, a2))."""
    if int(fs) == 48000:        # the standard's tabulated 48 kHz coefficients
        return (([1.53512485958697, -2.69169618940638, 1.19839281085285], [1.0, -1.69065929318241, 0.73248077421585]),
                ([1.0, -2.0, 1.0], [1.0, -1.99004745483398, 0.99007225036621]))
    # other rates: bilinear transform of the analogue prototypes (same method as common BS.1770 libraries)
    g, q, f0 = 3.999843853973347, 0.7071752369554196, 1681.974450955533
    k = np.tan(np.pi * f0 / fs)
    vh = 10.0 ** (g / 20.0)
    vb = vh ** 0.499666774155
    a0 = 1.0 + k / q + k * k
    b1 = [(vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0]
    a1 = [1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0]
    q2, f2 = 0.5003270373238773, 38.13547087602444
    k = np.tan(np.pi * f2 / fs)
    a0 = 1.0 + k / q2 + k * k
    return ((b1, a1), ([1.0, -2.0, 1.0], [1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q2 + k * k) / a0]))


try:
    from scipy.signal import lfilter as _lfilter
except Exception:               # scipy is optional
    _lfilter = None


def _biquad_impulse(b, a, n):
    """First n samples of a biquad's impulse response (direct form I recursion)."""
    h = np.zeros(n)
    x1 = x2 = y1 = y2 = 0.0
    for i in range(n):
        x0 = 1.0 if i == 0 else 0.0
        y0 = b[0] * x0 + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2
        h[i] = y0
        x2, x1, y2, y1 = x1, x0, y1, y0
    return h


def k_weight(x, fs):
    """Apply both K-weighting stages to x of shape (frames, channels)."""
    (b1, a1), (b2, a2) = k_weight_coeffs(fs)
    if _lfilter is not None:
        return _lfilter(b2, a2, _lfilter(b1, a1, x, axis=0), axis=0)
    # numpy-only: convolve with the cascade's impulse response (poles are at r ~ 0.995, so 2^16 taps is
    # far below the 1e-9 level) using one FFT per channel.
    taps = 1 << 16
    imp = np.zeros(taps)
    imp[0] = 1.0
    h = np.zeros(taps)
    st = [(0.0, 0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 0.0)]
    h1 = _biquad_impulse(b1, a1, taps)
    # second stage applied to the first stage's impulse response, by the same recursion
    y1 = y2 = x1 = x2 = 0.0
    for i in range(taps):
        x0 = h1[i]
        y0 = b2[0] * x0 + b2[1] * x1 + b2[2] * x2 - a2[1] * y1 - a2[2] * y2
        h[i] = y0
        x2, x1, y2, y1 = x1, x0, y1, y0
    n = x.shape[0]
    size = 1 << int(np.ceil(np.log2(n + taps)))
    H = np.fft.rfft(h, size)
    out = np.empty_like(x)
    for c in range(x.shape[1]):
        out[:, c] = np.fft.irfft(np.fft.rfft(x[:, c], size) * H, size)[:n]
    return out

# ---------------------------------------------------------------------------------------------- measurements


def integrated_lufs(x, fs):
    """BS.1770-4 integrated loudness. x: (frames, channels); channels are weighted 1.0 (L/R)."""
    y = k_weight(x, fs)
    block, hop = int(round(0.4 * fs)), int(round(0.1 * fs))     # 400 ms blocks, 75 % overlap
    n = y.shape[0]
    if n < block:
        return float("-inf")
    cs = np.concatenate([np.zeros((1, y.shape[1])), np.cumsum(y * y, axis=0)])
    starts = np.arange(0, n - block + 1, hop)
    z = (cs[starts + block] - cs[starts]) / block               # mean square per channel per block
    zs = z.sum(axis=1)                                          # channel-weighted sum
    with np.errstate(divide="ignore"):
        lk = -0.691 + 10.0 * np.log10(zs)
    keep = lk > -70.0                                           # absolute gate
    if not keep.any():
        return float("-inf")
    rel = -0.691 + 10.0 * np.log10(zs[keep].mean()) - 10.0      # relative gate
    keep &= lk > rel
    if not keep.any():
        return float("-inf")
    return float(-0.691 + 10.0 * np.log10(zs[keep].mean()))


def peak_dbfs(x):
    p = float(np.max(np.abs(x))) if x.size else 0.0
    return 20.0 * np.log10(p) if p > 0 else float("-inf")


def spectral_centroid(x, fs, nfft=4096):
    """Centroid of the long-term average power spectrum of the mono mix (Hann frames, 50 % overlap)."""
    m = x.mean(axis=1)
    if len(m) < nfft:
        return 0.0
    win = np.hanning(nfft)
    nfr = (len(m) - nfft) // (nfft // 2) + 1
    idx = np.arange(nfft)[None, :] + (nfft // 2) * np.arange(nfr)[:, None]
    p = (np.abs(np.fft.rfft(m[idx] * win, axis=1)) ** 2).mean(axis=0)
    f = np.fft.rfftfreq(nfft, 1.0 / fs)
    return float((f * p).sum() / p.sum()) if p.sum() > 0 else 0.0


def measure(path):
    x, fs = read_wav(path)
    return {"lufs": integrated_lufs(x, fs), "peak_db": peak_dbfs(x), "centroid_hz": spectral_centroid(x, fs)}


def combine(ms):
    """Combine per-seed measurements of one preset: energy mean of the LUFS values, max peak, mean centroid."""
    l = np.array([m["lufs"] for m in ms])
    return {"lufs": round(float(10.0 * np.log10(np.mean(10.0 ** (l / 10.0)))), 2),
            "peak_db": round(max(m["peak_db"] for m in ms), 2),
            "centroid_hz": round(float(np.mean([m["centroid_hz"] for m in ms])), 1),
            "seed_sd": round(float(np.std(l, ddof=1)), 2) if len(l) > 1 else 0.0, "seeds": len(l)}

# ---------------------------------------------------------------------------------------------- driver

PRESETS = ["LightRain", "HeavyStorm", "SeaStorm", "Sandstorm", "ForestDrizzle", "VillageRain", "CityDrizzle",
           "Snow", "Overcast", "Dust"]


def find_exe():
    names = ["offline_render.exe", "offline_render"]
    for root in ("build", "build-ci", os.path.join("build", "examples")):
        for pat in ("", "*", os.path.join("*", "*")):
            for n in names:
                for hit in glob.glob(os.path.join(REPO, root, pat, n)):
                    if os.path.isfile(hit):
                        return hit
    return None


def render_measure(exe, seconds, seed_indices, workdir):
    """Render one preset-seed at a time (keeps disk use small), measure it, delete the WAV."""
    out = {}
    for name in PRESETS:
        ms = []
        for k in seed_indices:
            subprocess.run([exe, workdir, str(seconds), "--preset", name, "--seed-index", str(k)], check=True,
                           stdout=subprocess.DEVNULL)
            path = os.path.join(workdir, name + ".wav")
            ms.append(measure(path))
            os.remove(path)
        out[name] = combine(ms)
    return out


def collect(wav_dir):
    """WAV directory: <Preset>.wav plus optional <Preset>.s<k>.wav seeds."""
    groups = {}
    for p in sorted(glob.glob(os.path.join(wav_dir, "*.wav"))):
        base = os.path.splitext(os.path.basename(p))[0]
        groups.setdefault(base.split(".s")[0] if ".s" in base else base, []).append(measure(p))
    return {k: combine(v) for k, v in groups.items()}


def print_table(res):
    print("%-14s %8s %9s %10s %8s %5s" % ("preset", "LUFS", "peak dBFS", "centroid Hz", "seed SD", "seeds"))
    for k, v in res.items():
        print("%-14s %8.2f %9.2f %10.1f %8.2f %5d" % (k, v["lufs"], v["peak_db"], v["centroid_hz"],
                                                      v["seed_sd"], v["seeds"]))


def main():
    ap = argparse.ArgumentParser(description="stormsynth loudness analyzer (BS.1770-4)")
    ap.add_argument("source", nargs="?", help="offline_render executable or a directory of WAV files "
                                              "(default: auto-detect build/**/offline_render)")
    ap.add_argument("--seconds", type=float, default=60.0, help="seconds per render (default 60)")
    ap.add_argument("--seeds", type=int, default=12,
                    help="independent seeds averaged per preset (energy mean of the LUFS values, default 12)")
    ap.add_argument("--sets", type=int, default=1,
                    help="measure this many independent sets of --seeds seeds and print the spread of the "
                         "reported value between sets (the table uses set 0)")
    ap.add_argument("--check", metavar="TABLE.json", help="compare with a table; exit 1 on drift")
    ap.add_argument("--tolerance", type=float, default=1.0, help="allowed LUFS drift for --check (default 1.0)")
    ap.add_argument("--write-table", nargs="?", const=DEFAULT_TABLE, metavar="TABLE.json",
                    help="write the measured table (default tests/loudness_table.json)")
    args = ap.parse_args()

    src = args.source
    spread = None
    if src and os.path.isdir(src):
        res = collect(src)
    else:
        exe = src or find_exe()
        if not exe or not os.path.isfile(exe):
            sys.exit("offline_render not found: build the examples first or pass its path (or a WAV directory)")
        K = args.seeds
        with tempfile.TemporaryDirectory(prefix="storm_wav_") as tmp:
            sets = []
            for st in range(max(args.sets, 1)):
                print("measuring set %d: %d presets x %d seeds x %.0f s" % (st, len(PRESETS), K, args.seconds),
                      file=sys.stderr)
                sets.append(render_measure(exe, args.seconds, range(st * K, st * K + K), tmp))
        res = sets[0]
        if len(sets) > 1:
            spread = {n: float(np.std([s[n]["lufs"] for s in sets], ddof=1)) for n in res}
    if not res:
        sys.exit("no WAV files found in " + str(src))
    print_table(res)
    if spread:
        print("\nSD of the reported LUFS across %d independent sets of %d seeds:" % (args.sets, args.seeds))
        for n, v in spread.items():
            print("  %-14s %.3f LU" % (n, v))
        print("  worst %.3f LU" % max(spread.values()))

    if args.write_table:
        table = {"version": 2, "sample_rate": 48000, "seconds": args.seconds, "seeds": args.seeds,
                 "method": "BS.1770-4 integrated LUFS (400 ms blocks, 75% overlap, -70 abs / -10 rel gate) of "
                           "canonical renders (examples/offline_render.cpp), energy mean over `seeds` seeds "
                           "(seed k = 1000 + 7919*preset + 104729*k)",
                 "presets": res}
        if spread:
            for n in res:
                table["presets"][n]["set_sd"] = round(spread[n], 3)
        with open(args.write_table, "w") as f:
            json.dump(table, f, indent=2)
            f.write("\n")
        print("wrote " + args.write_table)

    status = 0
    if args.check:
        with open(args.check) as f:
            ref = json.load(f)["presets"]
        print("\ncheck against %s (tolerance %.2f LU)" % (args.check, args.tolerance))
        for name, want in ref.items():
            got = res.get(name)
            if got is None:
                print("  FAIL %-14s missing from measurement" % name)
                status = 1
                continue
            d = got["lufs"] - want["lufs"]
            ok = abs(d) <= args.tolerance
            print("  %s %-14s %7.2f vs %7.2f  (%+.2f)" % ("ok  " if ok else "FAIL", name, got["lufs"], want["lufs"], d))
            status |= 0 if ok else 1
        print("loudness check " + ("passed" if status == 0 else "FAILED"))
    return status


if __name__ == "__main__":
    sys.exit(main())
