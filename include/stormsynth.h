// stormsynth.h - procedural weather ambience (rain, wind, thunder, surf, sand, snow). No samples.
// https://github.com/mrmario2202/stormsynth                                   MIT licence, see end of file.
//
// Single header, C++17, standard library only.
//
//   In exactly ONE .cpp file:   #define STORMSYNTH_IMPLEMENTATION
//                               #include "stormsynth.h"
//   Everywhere else:            #include "stormsynth.h"
//
// Quick start
//   storm::Synth synth(48000.0f);
//   synth.setPreset(storm::Preset::HeavyStorm, 1.0f, 3.0f);   // morph in over 3 s
//   // audio callback:
//   synth.render(interleavedStereo, frames);
//
// Real-time contract
//   * Control methods (setPreset, setParam, setMacro and its named wrappers, setMuffle, setDuck, setMasterGain,
//     setShelterDetail, setStereoWidth, triggerThunder, setThunderAuto, deserialize) are wait-free: they only
//     store atomics and may be called from any thread at any time. Call them from one control thread at a
//     time if you need their relative order to be preserved.
//   * render() runs on ONE thread at a time (the audio callback). It never allocates, locks, waits or does
//     I/O, and only touches memory owned by the Synth. Control changes are picked up every 64 samples
//     (1.3 ms at 48 kHz).
//   * setSampleRate() and reset() must not run concurrently with render().
//   * Within one 64-sample block a preset change is applied before parameter edits; setPreset() discards
//     parameter edits that were made earlier and not yet picked up.
//
// Output: interleaved stereo float32. A smooth peak limiter (-6 dBFS) and a soft clipper keep every sample
// at or below 0.97, even with master gain above 1.
//
// Loudness at intensity 1, master 1 (integrated, BS.1770, 48 kHz, mean of 32 x 60 s seeds; docs/loudness.md):
//   HeavyStorm / SeaStorm ~ -19.5 LUFS, Sandstorm ~ -21.6, LightRain ~ -26.5, Snow ~ -27.6, VillageRain ~ -31.2,
//   ForestDrizzle ~ -33.0, Overcast ~ -34.0, CityDrizzle ~ -34.1, Dust ~ -38.0. Check with tools/analyze.py.
//
// Determinism: the same seed and the same sequence of calls (relative to render block boundaries) give
// bit-identical output on the same platform and build.
//
// Origin: extracted and generalised from the procedural weather audio of the NieRWeather mod
// (https://github.com/mrmario2202/NieRWeather, MIT).

#ifndef STORMSYNTH_H
#define STORMSYNTH_H

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>

#define STORMSYNTH_VERSION_MAJOR 1
#define STORMSYNTH_VERSION_MINOR 0
#define STORMSYNTH_VERSION_PATCH 0
#define STORMSYNTH_VERSION_STRING "1.0.0"

namespace storm {

// ------------------------------------------------------------------------------------------------ presets
enum class Preset : uint8_t {
    Clear = 0,      // nothing: fades every layer out
    LightRain,      // steady shower on concrete, a few drips, light breeze
    HeavyStorm,     // downpour with rain sheets, gusty wind and occasional distant thunder
    SeaStorm,       // storm over open water: bubbly rain, strong wind, rolling surf
    Sandstorm,      // gusting, whistling wind with sand hiss and grit
    ForestDrizzle,  // soft hiss, drops tapping leaves, canopy drips
    VillageRain,    // gentle rain on wooden roofs, eaves drips
    CityDrizzle,    // fine drizzle on hard surfaces, sparse ticks
    Snow,           // hushed airy wind and a hollow mid-range breeze; nothing hits anything
    Overcast,       // faint low breeze only
    Dust,           // airy draft with sparse grit
    Count
};
constexpr int kNumPresets = (int)Preset::Count;

const char* presetName(Preset p);                       // "HeavyStorm"
const char* presetDescription(Preset p);
bool presetFromName(const char* name, Preset* out);    // case-insensitive; also accepts "heavy_storm", "heavy-storm"

// ------------------------------------------------------------------------------------------------ raw parameters
// Expert layer. Every sound the library makes is a function of these values (plus the output-stage controls
// below). Gains are linear amplitude where 1.0 means the layer's calibrated "0 dB" (about -20 LUFS solo).
enum class Param : uint8_t {
    BedGain, BedHP, BedLP, BedMod, BedGust,             // rain bed: filtered pink noise (also sand/snow hiss)
    DropRate, DropGain, DropFLo, DropFHi, DropRing,     // concrete: dry broadband ticks
    LeafRate, LeafGain, LeafFLo, LeafFHi, LeafRing,     // leaves: soft resonant taps
    DripRate, DripGain,                                 // eaves / canopy drips
    WoodRate, WoodGain,                                 // wood: low hollow knocks
    WaterRate, WaterGain,                               // water: plinks with rising Minnaert bubbles
    MetalRate, MetalGain,                               // metal: bright ringing tinks
    WindGain, WindFreq, WindQ, WindGust, WindGustRate, WindLow,   // wind band, gusts, low rumble
    GritGain, GritRate,                                 // sand / dust particles
    SurfGain,                                           // surf swells
    ThunderRate, ThunderGain, ThunderNear, ThunderSpread,   // automatic thunder (rolls/min) and distance range
    HollowGain,                                         // hollow mid-range wind (snow hush)
    SandEq,                                             // 3.2 kHz harshness cut on sand hiss (0..1)
    Count
};
constexpr int kNumParams = (int)Param::Count;

enum class Curve : uint8_t {
    Linear,   // show and drag linearly
    Log,      // frequencies, rates, times: drag on a log scale
    Gain      // linear amplitude: show as dB, drag on a perceptual (cubic) scale
};

struct ParamInfo {
    const char* name;         // "BedGain" (also the key used by serialize())
    const char* group;        // "Rain bed", "Concrete", ...
    const char* unit;         // "", "Hz", "/s", "/min", "s"
    const char* description;
    float min, max, def;
    Curve curve;
};
const ParamInfo& paramInfo(int index);    // index in [0, kNumParams); out of range returns a dummy entry
inline const ParamInfo& paramInfo(Param p) { return paramInfo((int)p); }
bool paramFromName(const char* name, Param* out);

// ------------------------------------------------------------------------------------------------ macro controls
// Friendly handles (what demo sliders drive). Each macro owns a disjoint set of raw params; reading a macro is
// a pure function of the raw values, so macros follow preset morphs. Setting one rewrites the params it owns.
enum class Macro : uint8_t {
    RainIntensity,   // 0..1  rain bed level; scales all impact rates
    DropSize,        // 0..1  small/bright .. big/dull impacts (concrete and leaf pitch ranges)
    Concrete,        // 0..1  surface mix: level of each surface's impacts
    Leaves,
    Wood,
    Water,
    Metal,
    WindSpeed,       // 0..1  wind level, pitch and low rumble
    Gustiness,       // 0..1  gust depth and speed
    Whistle,         // 0..1  wind band resonance (Q)
    SandGrit,        // 0..1  sand particles and sand EQ
    Surf,            // 0..1  surf swells
    ThunderRate,     // 0..10 automatic rolls per minute
    ThunderDistance, // 0..1  nearest automatic strike (0 = overhead crack, 1 = far rumble)
    SnowHush,        // 0..1  hollow mid-range wind
    Muffle,          // 0..1  indoor / sheltered: low-pass + nearby roof taps when it rains
    ShelterDetail,   // 0..2  level of the nearby roof taps and eaves drips while muffled
    StereoWidth,     // 0..2  0 = mono, 1 = natural, 2 = extra wide
    Master,          // 0..2  output gain (linear)
    Count
};
constexpr int kNumMacros = (int)Macro::Count;

struct MacroInfo {
    const char* name;    // "RainIntensity"
    const char* label;   // "Rain intensity"
    const char* group;   // "Rain", "Surfaces", "Wind", "Thunder", "Space"
    const char* unit;
    float min, max, def;
};
const MacroInfo& macroInfo(int index);
inline const MacroInfo& macroInfo(Macro m) { return macroInfo((int)m); }
bool macroFromName(const char* name, Macro* out);

// ------------------------------------------------------------------------------------------------ DSP building blocks
namespace detail {
struct Rng {
    uint32_t s;
    inline uint32_t u32() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    inline float uni() { return (u32() >> 8) * (1.0f / 16777216.0f); }        // [0,1)
    inline float bi() { return (float)(int32_t)u32() * (1.0f / 2147483648.0f); }    // [-1,1)
};
struct Svf {  // Simper/Cytomic trapezoidal state-variable filter
    float ic1, ic2, a1, a2, a3, k;
    void set(float fc, float q, float fs);
    inline void tick(float v0, float& lp, float& bp, float& hp) {
        float v3 = v0 - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        lp = v2; bp = v1; hp = v0 - k * v1 - v2;
    }
    inline float lp(float x) { float l, b, h; tick(x, l, b, h); return l; }
    inline float hp(float x) { float l, b, h; tick(x, l, b, h); return h; }
    inline float bpn(float x) { float l, b, h; tick(x, l, b, h); return b * k; }  // unity peak
};
struct Pink { float b0, b1, b2; inline float tick(float w) {   // Kellet-style 3-pole pink filter
    b0 = 0.99765f * b0 + w * 0.0990460f; b1 = 0.96300f * b1 + w * 0.2965164f;
    b2 = 0.57000f * b2 + w * 1.0526913f; return (b0 + b1 + b2 + w * 0.1848f) * 0.25f; } };
struct Brown { float y; inline float tick(float w) { y = 0.9985f * y + 0.0545f * w; return y; } };
struct Gust {  // random-target, 2nd-order smoothed control signal in ~[0.12, 1]
    float target, s1, s2, timer;
    void step(float dt, float rate, Rng& r);
};
struct Voice {
    float tAmp, tMul;                   // excitation burst envelope
    float c1, c2, norm, y1, y2;         // 2-pole resonator ("tick")
    float bAmp, bMul, ph, dph, dphInc;  // chirped bubble sine (Minnaert-style)
    float gL, gR;
    int32_t life;                       // samples left
    int32_t delay;                      // start offset inside the block it was spawned in
};
constexpr int kVoices = 64;
struct ImpactLayer {
    Voice voices[kVoices];
    int nextVoice;
    void spawn(Rng& r, float fs, int chunk, float gain, float fLo, float fHi, float ring,
               float bubbleProb, float tickBurst, float bubbleFreqScale);
    void process(float* L, float* R, int n, Rng& r);
    bool active() const;
};
constexpr int kThunderVoices = 4;
struct ThunderVoice {
    bool active;
    int32_t t, len, rel;
    int nb;
    float on[6], amp[6], atk[6], atkC[6], dec[6], decM[6];
    float fc, fcEnd, fcCoef, gain, panL, panR;
    // crack/clap for near strikes: 2 direct bursts + 2 duller slap-back echoes (opposite pan)
    float crack, cOn[4], cAmp[4], cAtk[4], cAtkC[4], cDec[4], cDecM[4];
    int32_t crackLen;
    Svf lpL, lpR, subL, subR, crHp, crLp, slapLp;
    Brown bl, br, bc;
};
}  // namespace detail

// ------------------------------------------------------------------------------------------------ Synth
class Synth {
public:
    explicit Synth(float sampleRate = 48000.0f, uint32_t seed = 0x9E3779B9u);
    Synth(const Synth&) = delete;
    Synth& operator=(const Synth&) = delete;

    // ---------------------------------------------------------------- layer 1: presets (any thread)
    // Morph from whatever is audible now to preset `p` at `intensity` (0..1) over `fadeSeconds`
    // (< 0: use setDefaultFade(), initially 4 s; 0: jump). Calling again mid-morph restarts from the current
    // state, so transitions are always continuous. Preset::Clear fades everything out.
    void setPreset(Preset p, float intensity = 1.0f, float fadeSeconds = -1.0f);
    void setDefaultFade(float seconds);

    // ---------------------------------------------------------------- layer 2: macro controls (any thread)
    void setMacro(Macro m, float value);
    float macro(Macro m) const;         // live value: follows preset morphs (updated every 64 samples)
    float macroTarget(Macro m) const;   // where it is heading

    void setRainIntensity(float v)   { setMacro(Macro::RainIntensity, v); }
    void setDropSize(float v)        { setMacro(Macro::DropSize, v); }
    void setSurfaceMix(float concrete, float leaves, float wood, float water, float metal) {
        setMacro(Macro::Concrete, concrete); setMacro(Macro::Leaves, leaves); setMacro(Macro::Wood, wood);
        setMacro(Macro::Water, water); setMacro(Macro::Metal, metal);
    }
    void setWindSpeed(float v)       { setMacro(Macro::WindSpeed, v); }
    void setGustiness(float v)       { setMacro(Macro::Gustiness, v); }
    void setWhistle(float v)         { setMacro(Macro::Whistle, v); }
    void setSandGrit(float v)        { setMacro(Macro::SandGrit, v); }
    void setSurf(float v)            { setMacro(Macro::Surf, v); }
    void setThunderRate(float perMinute) { setMacro(Macro::ThunderRate, perMinute); }
    void setThunderDistance(float v) { setMacro(Macro::ThunderDistance, v); }
    void setSnowHush(float v)        { setMacro(Macro::SnowHush, v); }

    // ---------------------------------------------------------------- output stage (any thread)
    // Occlusion: 0 = open air, 1 = muffled (-8 dB, LP ~700 Hz). During rain, nearby roof taps and eaves drips
    // are blended in after the low-pass. `seconds` = smoothing time constant.
    void setMuffle(float amount, float seconds = 1.0f);
    void setShelterDetail(float linear);                 // roof taps / eaves level while muffled, 0..2, default 1
    void setStereoWidth(float width);                    // 0..2, default 1 (smoothed)
    void setMasterGain(float linear);                    // 0..4, default 1 (smoothed ~80 ms)
    // Duck: 0 = none, 1 = silent. `seconds` = smoothing time constant (pause menu: 1 over 0.15 s;
    // dialogue: 0.4 over 0.8 s).
    void setDuck(float amount, float seconds = 0.35f);

    // ---------------------------------------------------------------- layer 3: raw params (any thread)
    // Glides to `value` (clamped to paramInfo range) over `glideSeconds`; overrides any preset morph for
    // that param.
    void setParam(Param p, float value, float glideSeconds = 0.1f);
    float getParam(Param p) const;       // live value (updated every 64 samples)
    float paramTarget(Param p) const;    // last value requested by setPreset / setParam

    // ---------------------------------------------------------------- events (any thread)
    // Thunder roll now. distance01: 0 = close crack, 1 = very distant rumble (below 0.5 the roll opens with
    // a crack). pan: -1 left .. +1 right; NaN = random. Ignored while all thunder voices are busy.
    void triggerThunder(float distance01 = 0.85f, float pan = NAN);
    void setThunderAuto(bool enabled);   // automatic thunder from ThunderRate (default on)

    // ---------------------------------------------------------------- state (control thread; allocates)
    // Compact text form of every raw param that differs from its default plus the output-stage controls,
    // e.g. "v1,BedGain:0.707945764,DropRate:420,Muffle:0.5". Same format as the demo's "copy settings".
    std::string serialize() const;
    // Applies a serialize() string: listed values are set, every other param returns to its default.
    // Accepts "p=HeavyStorm" / "p=HeavyStorm&i=0.8" preset links too. Returns false on malformed input
    // (nothing is changed in that case).
    bool deserialize(const char* text, float glideSeconds = 0.1f);

    // ---------------------------------------------------------------- audio thread
    void render(float* interleavedStereo, uint32_t frames);
    // Drop pending impacts and thunder (e.g. after an audio-device outage); keeps weather and morph state.
    void discardTransientEvents();
    // True when nothing is audible and nothing is fading or decaying (caller may skip render and output 0).
    bool idle() const { return idle_.load(std::memory_order_relaxed); }

    // ---------------------------------------------------------------- setup (not concurrently with render)
    void setSampleRate(float sampleRate);
    float sampleRate() const { return fs_; }
    void reset();

    // ---------------------------------------------------------------- tools / tests (not thread-safe)
    static void presetParams(Preset p, float intensity, float* outParams);   // kNumParams floats

private:
    void pollControls();
    void retarget(Preset p, float intensity, float fadeSec);
    void advanceFade(int n);
    void processChunk(float* out, int n);
    void startThunder(float distance01, float pan = NAN);
    void publishLive();
    void flushDenormals();
    float macroFrom(Macro m, const float* p) const;

    float fs_;
    detail::Rng rng_;

    // morph state (audio thread only)
    float cur_[kNumParams];
    float from_[kNumParams];
    float to_[kNumParams];
    float fadePos_, fadeLen_;  // seconds
    float glidePos_[kNumParams], glideLen_[kNumParams];   // per-param edits (setParam)
    bool anyGlide_;
    uint64_t lastCmd_;
    uint32_t thunderSeen_;

    // control mailboxes (written by any thread)
    std::atomic<uint64_t> cmd_;        // [63:40] serial, [39:32] preset, [31:16] intensity q16, [15:0] fade 0.1 s
    std::atomic<uint32_t> serial_;
    std::atomic<float> fadeSec_;
    std::atomic<float> duckTarget_, duckTau_, master_, muffleTarget_, muffleTau_, shelterDetailTarget_, widthTarget_;
    std::atomic<uint32_t> thunderReq_;
    std::atomic<float> thunderDist_;
    std::atomic<float> thunderPan_;
    std::atomic<bool> thunderAuto_;
    std::atomic<bool> idle_;
    std::atomic<uint64_t> paramDirty_;   // [61:38] preset epoch (cmd serial), [37:0] params edited since
    static constexpr int kEpochShift = 38;
    static constexpr uint64_t kEditMask = (1ull << kEpochShift) - 1;
    std::atomic<float> paramReq_[kNumParams];
    std::atomic<float> paramGlide_[kNumParams];
    std::atomic<float> paramTarget_[kNumParams];   // control-side shadow of targets (serialize, macros)
    std::atomic<float> paramLive_[kNumParams];     // published by render()

    // smoothing / output stage
    double duck_;
    float gain_, muffle_, lim_, width_;
    double shelterDetail_;
    detail::Svf mufL_, mufR_;
    float dcxL_, dcyL_, dcxR_, dcyR_;

    // layers
    detail::Pink bedPinkL_, bedPinkR_;
    detail::Svf bedHpL_, bedHpR_, bedLpL_, bedLpR_;
    detail::Gust bedLfo_;
    float bedModPrev_;

    detail::ImpactLayer drops_, leaves_, drips_;
    detail::ImpactLayer wood_, water_, metal_;
    detail::ImpactLayer roof_, eaves_;
    detail::Rng coverRng_;                        // separate streams: optional layers never change the
    detail::Rng woodRng_, waterRng_, metalRng_;   // sequence of the main weather layers

    detail::Pink windPinkL_, windPinkR_;
    detail::Brown windBrownL_, windBrownR_;
    detail::Svf windBpL_, windBpR_, windBp2L_, windBp2R_, windLpL_, windLpR_;
    detail::Gust gust_, gustR_, flutter_;
    float gustPrevL_, gustPrevR_;
    detail::Svf hollowL_, hollowR_;
    detail::Gust hollowLfo_;
    float hollowPrev_;

    detail::Svf gritHpL_, gritHpR_, gritLpL_, gritLpR_;
    detail::Svf sandEqL_, sandEqR_;

    detail::Brown surfBL_, surfBR_;
    detail::Svf surfLpL_, surfLpR_;
    float surfPh_[2], surfRate_[2], surfPrev_[2];

    detail::ThunderVoice thunder_[detail::kThunderVoices];
    float thunderCooldown_;

    float bufL_[64], bufR_[64];
};

}  // namespace storm

#endif  // STORMSYNTH_H

// ================================================================================================ implementation
#if defined(STORMSYNTH_IMPLEMENTATION) && !defined(STORMSYNTH_IMPLEMENTATION_DONE)
#define STORMSYNTH_IMPLEMENTATION_DONE

#include <clocale>
#include <new>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Flush denormals to zero inside render() where SSE is available (x86/x64). Elsewhere (ARM, WASM, or with
// STORMSYNTH_NO_FTZ) render() zeroes tiny decaying state once per 64-sample block instead (Synth::flushDenormals).
#if !defined(STORMSYNTH_NO_FTZ) && (defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1))
#include <xmmintrin.h>
#define STORMSYNTH_FTZ 1
#else
#define STORMSYNTH_FTZ 0
#endif

namespace storm {
namespace {

using namespace detail;

constexpr float kPi = 3.14159265358979f;
constexpr int kChunk = 64;

inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline float smoothstep(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
inline float db(float d) { return std::pow(10.0f, d / 20.0f); }

// sin(2*pi*p) for p in [0,1), max abs error ~1e-3 (plenty for noisy ambience)
inline float sin2pi(float p) {
    float x = p * (2.0f * kPi) - kPi;
    float y = (4.0f / kPi) * x - (4.0f / (kPi * kPi)) * x * std::fabs(x);
    y = 0.225f * (y * std::fabs(y) - y) + y;
    return -y;
}

// Knuth Poisson sampler; lambda is small here (< ~1 per 64-sample block).
inline int poisson(Rng& r, float lambda) {
    if (lambda <= 0.0f) return 0;
    if (lambda > 8.0f) {
        float g = (r.uni() + r.uni() + r.uni() - 1.5f) * 2.0f;
        int k = (int)(lambda + g * std::sqrt(lambda) + 0.5f);
        return k < 0 ? 0 : k;
    }
    float L = std::exp(-lambda), p = 1.0f;
    int k = 0;
    do { ++k; p *= r.uni(); } while (p > L && k < 32);
    return k - 1;
}

// ---- parameter metadata ----
enum Kind : uint8_t { kLin, kGain, kFreq, kRate };
enum Group : uint8_t { gBed, gDrop, gLeaf, gDrip, gWood, gWater, gMetal, gWind, gGrit, gSurf, gThunder, gCount };

struct ParamDef { Kind kind; Group group; };
const ParamDef kDef[kNumParams] = {
    {kGain, gBed}, {kFreq, gBed}, {kFreq, gBed}, {kLin, gBed}, {kLin, gBed},
    {kRate, gDrop}, {kGain, gDrop}, {kFreq, gDrop}, {kFreq, gDrop}, {kFreq, gDrop},
    {kRate, gLeaf}, {kGain, gLeaf}, {kFreq, gLeaf}, {kFreq, gLeaf}, {kFreq, gLeaf},
    {kRate, gDrip}, {kGain, gDrip},
    {kRate, gWood}, {kGain, gWood},
    {kRate, gWater}, {kGain, gWater},
    {kRate, gMetal}, {kGain, gMetal},
    {kGain, gWind}, {kFreq, gWind}, {kFreq, gWind}, {kLin, gWind}, {kFreq, gWind}, {kGain, gWind},
    {kGain, gGrit}, {kRate, gGrit},
    {kGain, gSurf},
    {kRate, gThunder}, {kGain, gThunder}, {kLin, gThunder}, {kLin, gThunder},
    {kGain, gWind}, {kLin, gBed},
};

const ParamInfo kInfo[kNumParams] = {
    {"BedGain", "Rain bed", "", "Level of the filtered pink-noise rain bed (also sand and snow hiss)", 0, 2, 0, Curve::Gain},
    {"BedHP", "Rain bed", "Hz", "Rain bed high-pass corner", 20, 8000, 600, Curve::Log},
    {"BedLP", "Rain bed", "Hz", "Rain bed low-pass corner", 500, 18000, 7000, Curve::Log},
    {"BedMod", "Rain bed", "", "Slow random level drift of the bed", 0, 1, 0.2f, Curve::Linear},
    {"BedGust", "Rain bed", "", "How much wind gusts swell the bed (rain sheets)", 0, 1, 0, Curve::Linear},
    {"DropRate", "Concrete", "/s", "Concrete impacts per second", 0, 1000, 0, Curve::Log},
    {"DropGain", "Concrete", "", "Concrete impact level", 0, 2, 0, Curve::Gain},
    {"DropFLo", "Concrete", "Hz", "Lowest tick pitch (big drops)", 100, 12000, 1500, Curve::Log},
    {"DropFHi", "Concrete", "Hz", "Highest tick pitch (small drops)", 200, 16000, 6000, Curve::Log},
    {"DropRing", "Concrete", "s", "Tick ring time", 0.0001f, 0.003f, 0.0007f, Curve::Log},
    {"LeafRate", "Leaves", "/s", "Leaf taps per second", 0, 600, 0, Curve::Log},
    {"LeafGain", "Leaves", "", "Leaf tap level", 0, 2, 0, Curve::Gain},
    {"LeafFLo", "Leaves", "Hz", "Lowest leaf tap pitch", 100, 8000, 600, Curve::Log},
    {"LeafFHi", "Leaves", "Hz", "Highest leaf tap pitch", 200, 10000, 2500, Curve::Log},
    {"LeafRing", "Leaves", "s", "Leaf tap ring time", 0.001f, 0.03f, 0.005f, Curve::Log},
    {"DripRate", "Drips", "/s", "Eaves / canopy drips per second", 0, 10, 0, Curve::Log},
    {"DripGain", "Drips", "", "Drip level", 0, 2, 0, Curve::Gain},
    {"WoodRate", "Wood", "/s", "Knocks on wood per second", 0, 600, 0, Curve::Log},
    {"WoodGain", "Wood", "", "Wood knock level", 0, 2, 0, Curve::Gain},
    {"WaterRate", "Water", "/s", "Drops into water per second", 0, 800, 0, Curve::Log},
    {"WaterGain", "Water", "", "Water plink and bubble level", 0, 2, 0, Curve::Gain},
    {"MetalRate", "Metal", "/s", "Tinks on metal per second", 0, 300, 0, Curve::Log},
    {"MetalGain", "Metal", "", "Metal tink level", 0, 2, 0, Curve::Gain},
    {"WindGain", "Wind", "", "Wind band level", 0, 2, 0, Curve::Gain},
    {"WindFreq", "Wind", "Hz", "Wind band centre", 80, 2000, 400, Curve::Log},
    {"WindQ", "Wind", "", "Wind band resonance (whistle)", 0.3f, 5, 0.8f, Curve::Log},
    {"WindGust", "Wind", "", "Gust depth", 0, 1, 0.5f, Curve::Linear},
    {"WindGustRate", "Wind", "Hz", "Gust speed", 0.01f, 1, 0.1f, Curve::Log},
    {"WindLow", "Wind", "", "Low wind rumble level", 0, 2, 0, Curve::Gain},
    {"GritGain", "Sand", "", "Sand / dust particle level", 0, 2, 0, Curve::Gain},
    {"GritRate", "Sand", "/s", "Particles per second", 0, 6000, 0, Curve::Log},
    {"SurfGain", "Surf", "", "Surf swell level", 0, 2, 0, Curve::Gain},
    {"ThunderRate", "Thunder", "/min", "Automatic thunder rolls per minute", 0, 10, 0, Curve::Linear},
    {"ThunderGain", "Thunder", "", "Thunder level", 0, 2, 0, Curve::Gain},
    {"ThunderNear", "Thunder", "", "Nearest automatic strike (0 = overhead, 1 = far)", 0, 1, 0.55f, Curve::Linear},
    {"ThunderSpread", "Thunder", "", "Distance range of automatic strikes", 0, 1, 0.45f, Curve::Linear},
    {"HollowGain", "Wind", "", "Hollow mid-range wind (snow hush)", 0, 2, 0, Curve::Gain},
    {"SandEq", "Rain bed", "", "3.2 kHz cut on sand hiss and grit (long-listening comfort)", 0, 1, 0, Curve::Linear},
};

const MacroInfo kMacroInfo[kNumMacros] = {
    {"RainIntensity", "Rain intensity", "Rain", "", 0, 1, 0},
    {"DropSize", "Drop size", "Rain", "", 0, 1, 0.2925f},
    {"Concrete", "Concrete", "Surfaces", "", 0, 1, 0},
    {"Leaves", "Leaves", "Surfaces", "", 0, 1, 0},
    {"Wood", "Wood", "Surfaces", "", 0, 1, 0},
    {"Water", "Water", "Surfaces", "", 0, 1, 0},
    {"Metal", "Metal", "Surfaces", "", 0, 1, 0},
    {"WindSpeed", "Wind speed", "Wind", "", 0, 1, 0},
    {"Gustiness", "Gustiness", "Wind", "", 0, 1, 0.5f},
    {"Whistle", "Whistle", "Wind", "", 0, 1, 0.12f},
    {"SandGrit", "Sand grit", "Wind", "", 0, 1, 0},
    {"Surf", "Surf", "Wind", "", 0, 1, 0},
    {"ThunderRate", "Thunder rate", "Thunder", "/min", 0, 10, 0},
    {"ThunderDistance", "Thunder distance", "Thunder", "", 0, 1, 0.6875f},
    {"SnowHush", "Snow hush", "Wind", "", 0, 1, 0},
    {"Muffle", "Muffle (indoors)", "Space", "", 0, 1, 0},
    {"ShelterDetail", "Shelter detail", "Space", "", 0, 2, 1},
    {"StereoWidth", "Stereo width", "Space", "", 0, 2, 1},
    {"Master", "Master", "Space", "", 0, 2, 1},
};

const char* const kPresetNames[kNumPresets] = {
    "Clear", "LightRain", "HeavyStorm", "SeaStorm", "Sandstorm", "ForestDrizzle",
    "VillageRain", "CityDrizzle", "Snow", "Overcast", "Dust"};
const char* const kPresetDesc[kNumPresets] = {
    "Silence: every layer fades out",
    "Steady shower on concrete, a few drips, light breeze",
    "Downpour with rain sheets, gusty wind and occasional distant thunder",
    "Storm over open water: bubbly rain, strong wind, rolling surf",
    "Gusting, whistling wind with sand hiss and grit",
    "Soft hiss, drops tapping leaves, canopy drips",
    "Gentle rain on wooden roofs, eaves drips",
    "Fine drizzle on hard city surfaces, sparse ticks",
    "Hushed airy wind and a hollow mid-range breeze",
    "Faint low breeze only",
    "Airy draft with sparse grit"};

// Per-layer normalisation: a continuous layer at gain 1 measures about -20 LUFS solo; impact layers are
// normalised at their calibration rate. Re-measure with tools/analyze.py after changing any DSP.
constexpr float kBedNorm = 0.25f;
constexpr float kDropNorm = 1.0f;
constexpr float kLeafNorm = 2.0f;
constexpr float kDripNorm = 1.0f;
constexpr float kWoodNorm = 5.0f;
constexpr float kWaterNorm = 0.5f;
constexpr float kMetalNorm = 14.0f;
constexpr float kWindNorm = 0.54f;
constexpr float kWindLowNorm = 0.55f;
constexpr float kGritNorm = 0.44f;
constexpr float kSurfNorm = 0.9f;
constexpr float kThunderNorm = 0.75f;
constexpr float kHollowNorm = 0.5f;
constexpr float kCrackNorm = 2.5f;   // near crack peaks at about the -6 dBFS limiter threshold
// Sand hiss + grit: broad -2 dB bell at 3.2 kHz (long-listening harshness), x + (g - 1) * bp(x).
constexpr float kSandEqHz = 3200.0f, kSandEqQ = 0.6f, kSandEqCut = 0.79433f;   // 10^(-2/20)

constexpr float kLimThresh = 0.5f;   // -6 dBFS
constexpr float kMuffleMinHz = 700.0f;
constexpr float kMuffleMaxHz = 20000.0f;

bool nameEq(const char* canonical, const char* s) {   // case-insensitive, ignores '_', '-', ' '
    for (;;) {
        while (*s == '_' || *s == '-' || *s == ' ') ++s;
        char a = *canonical, b = *s;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
        if (!a) return true;
        ++canonical; ++s;
    }
}

const ParamInfo kDummyParam = {"?", "", "", "", 0, 0, 0, Curve::Linear};
const MacroInfo kDummyMacro = {"?", "?", "", "", 0, 0, 0};

}  // namespace

// ------------------------------------------------------------------ names and metadata
const char* presetName(Preset p) { int i = (int)p; return (i >= 0 && i < kNumPresets) ? kPresetNames[i] : "?"; }
const char* presetDescription(Preset p) { int i = (int)p; return (i >= 0 && i < kNumPresets) ? kPresetDesc[i] : ""; }
bool presetFromName(const char* s, Preset* out) {
    if (!s || !out) return false;
    for (int i = 0; i < kNumPresets; ++i)
        if (nameEq(kPresetNames[i], s)) { *out = (Preset)i; return true; }
    if (nameEq("None", s)) { *out = Preset::Clear; return true; }
    return false;
}
const ParamInfo& paramInfo(int i) { return (i >= 0 && i < kNumParams) ? kInfo[i] : kDummyParam; }
bool paramFromName(const char* s, Param* out) {
    if (!s || !out) return false;
    for (int i = 0; i < kNumParams; ++i)
        if (nameEq(kInfo[i].name, s)) { *out = (Param)i; return true; }
    return false;
}
const MacroInfo& macroInfo(int i) { return (i >= 0 && i < kNumMacros) ? kMacroInfo[i] : kDummyMacro; }
bool macroFromName(const char* s, Macro* out) {
    if (!s || !out) return false;
    for (int i = 0; i < kNumMacros; ++i)
        if (nameEq(kMacroInfo[i].name, s)) { *out = (Macro)i; return true; }
    return false;
}

// ------------------------------------------------------------------ helpers
namespace detail {
void Svf::set(float fc, float q, float fs) {
    fc = clampf(fc, 10.0f, 0.45f * fs);
    float g = std::tan(kPi * fc / fs);
    k = 1.0f / (q < 0.05f ? 0.05f : q);
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void Gust::step(float dt, float rate, Rng& r) {
    rate = rate < 0.005f ? 0.005f : rate;
    timer -= dt;
    if (timer <= 0.0f) {
        float u = r.uni();
        target = 0.12f + 0.88f * std::pow(u, 0.9f);
        timer = (0.4f + 1.2f * r.uni()) / rate;
    }
    float a = 1.0f - std::exp(-dt * rate * 2.5f);
    s1 += (target - s1) * a;
    s2 += (s1 - s2) * a;
}

void ImpactLayer::spawn(Rng& r, float fs, int chunk, float gain, float fLo, float fHi,
                        float ring, float bubbleProb, float tickBurst, float bubbleFreqScale) {
    Voice& v = voices[nextVoice];
    nextVoice = (nextVoice + 1) % kVoices;   // round-robin: steals the oldest (by then ~-60 dB) voice
    float u = r.uni();
    float size = u * u;                      // mostly small drops, a few big ones
    float a = gain * (0.22f + 0.78f * size);
    float lf = std::log(fHi) + (std::log(fLo) - std::log(fHi)) * (0.55f * size + 0.45f * r.uni());
    float f = clampf(std::exp(lf), 60.0f, 0.42f * fs);
    float w = 2.0f * kPi * f / fs;
    float ringT = ring * (0.6f + 0.8f * r.uni()) * (0.8f + 0.6f * size);
    float rr = std::exp(-1.0f / (ringT * fs));
    v.c1 = 2.0f * rr * std::cos(w);
    v.c2 = rr * rr;
    // normalise resonator peak gain to ~1, then compensate for the short excitation burst
    v.norm = (1.0f - rr) * std::sqrt(1.0f - 2.0f * rr * std::cos(2.0f * w) + rr * rr) * 6.0f;
    v.y1 = v.y2 = 0.0f;
    v.tAmp = a;
    v.tMul = std::exp(-1.0f / (tickBurst * fs));
    float life = 7.0f * (ringT > tickBurst ? ringT : tickBurst);
    v.bAmp = 0.0f;
    v.bMul = 1.0f;
    v.ph = 0.0f;
    v.dph = 0.0f;
    v.dphInc = 0.0f;
    if (r.uni() < bubbleProb) {
        float fb = clampf(f * bubbleFreqScale * (0.8f + 0.4f * r.uni()), 200.0f, 0.3f * fs);
        float d = 0.13f * fb + 0.0072f * std::pow(fb, 1.5f);   // van den Doel bubble damping (1/s)
        float tau = 2.5f / d;
        v.bAmp = a * 0.55f;
        v.bMul = std::exp(-1.0f / (tau * fs));
        v.dph = fb / fs;
        v.dphInc = v.dph * (0.15f * d) / fs;                     // rising chirp
        if (7.0f * tau > life) life = 7.0f * tau;
    }
    float p = r.uni();                       // independent equal-power pan per drop
    v.gL = std::cos(p * 0.5f * kPi);
    v.gR = std::sin(p * 0.5f * kPi);
    v.life = (int32_t)(life * fs) + 1;
    v.delay = (int32_t)(r.uni() * (float)chunk);
}

void ImpactLayer::process(float* L, float* R, int n, Rng& r) {
    for (int k = 0; k < kVoices; ++k) {
        Voice& v = voices[k];
        if (v.life <= 0) continue;
        int i = 0;
        if (v.delay > 0) {               // impact starts part-way through this block
            if (v.delay >= n) { v.delay -= n; continue; }
            i = v.delay;
            v.delay = 0;
        }
        float tAmp = v.tAmp, y1 = v.y1, y2 = v.y2, bAmp = v.bAmp, ph = v.ph, dph = v.dph;
        const float tMul = v.tMul, c1 = v.c1, c2 = v.c2, norm = v.norm, bMul = v.bMul, dInc = v.dphInc;
        const float gL = v.gL, gR = v.gR;
        int32_t life = v.life;
        if (bAmp > 0.0f) {
            for (; i < n && life > 0; ++i, --life) {
                float x = r.bi() * tAmp;
                tAmp *= tMul;
                float y = norm * x + c1 * y1 - c2 * y2;
                y2 = y1; y1 = y;
                float s = y + bAmp * sin2pi(ph);
                ph += dph; if (ph >= 1.0f) ph -= 1.0f;
                dph += dInc; if (dph > 0.45f) { dph = 0.45f; bAmp = 0.0f; }
                bAmp *= bMul;
                L[i] += s * gL; R[i] += s * gR;
            }
        } else {
            for (; i < n && life > 0; ++i, --life) {
                float x = r.bi() * tAmp;
                tAmp *= tMul;
                float y = norm * x + c1 * y1 - c2 * y2;
                y2 = y1; y1 = y;
                L[i] += y * gL; R[i] += y * gR;
            }
        }
        v.tAmp = tAmp; v.y1 = y1; v.y2 = y2; v.bAmp = bAmp; v.ph = ph; v.dph = dph; v.life = life;
    }
}

bool ImpactLayer::active() const {
    for (int k = 0; k < kVoices; ++k) if (voices[k].life > 0) return true;
    return false;
}
}  // namespace detail

// ------------------------------------------------------------------ presets
// Values at intensity 1.0. Gains in dB relative to the layer's "0 dB" (~ -20 LUFS solo); unset = off.
void Synth::presetParams(Preset w, float intensity, float* p) {
    for (int i = 0; i < kNumParams; ++i) p[i] = kInfo[i].def;
    const float OFF = -1000.0f;
    float g[kNumParams];
    for (int i = 0; i < kNumParams; ++i) g[i] = OFF;
    auto set = [&](Param k, float v) { if (kDef[(int)k].kind == kGain) g[(int)k] = v; else p[(int)k] = v; };
    using P = Param;

    switch (w) {
    case Preset::LightRain:
        set(P::BedGain, -9); set(P::BedHP, 700); set(P::BedLP, 7500); set(P::BedMod, 0.25f); set(P::BedGust, 0.1f);
        set(P::DropRate, 140); set(P::DropGain, -5); set(P::DropFLo, 600); set(P::DropFHi, 7500);
        set(P::DripRate, 0.5f); set(P::DripGain, -14);
        set(P::WindGain, -20); set(P::WindFreq, 380); set(P::WindQ, 0.8f); set(P::WindGust, 0.6f); set(P::WindGustRate, 0.1f);
        set(P::WindLow, -28);
        break;
    case Preset::HeavyStorm:
        set(P::BedGain, -3); set(P::BedHP, 260); set(P::BedLP, 9000); set(P::BedMod, 0.25f); set(P::BedGust, 0.55f);
        set(P::DropRate, 420); set(P::DropGain, -11); set(P::DropFLo, 1400); set(P::DropFHi, 6500);
        set(P::DripRate, 1.5f); set(P::DripGain, -14);
        set(P::WindGain, -7); set(P::WindFreq, 480); set(P::WindQ, 1.6f); set(P::WindGust, 0.8f); set(P::WindGustRate, 0.16f);
        set(P::WindLow, -14);
        set(P::ThunderRate, 1.1f); set(P::ThunderGain, -2);
        break;
    case Preset::SeaStorm:
        set(P::BedGain, -5); set(P::BedHP, 300); set(P::BedLP, 8500); set(P::BedMod, 0.25f); set(P::BedGust, 0.6f);
        set(P::DropRate, 260); set(P::DropGain, -14); set(P::DropFLo, 1000); set(P::DropFHi, 5000);
        set(P::WindGain, -6); set(P::WindFreq, 520); set(P::WindQ, 1.9f); set(P::WindGust, 0.85f); set(P::WindGustRate, 0.18f);
        set(P::WindLow, -13);
        set(P::SurfGain, -4);
        set(P::ThunderRate, 0.8f); set(P::ThunderGain, -3);
        break;
    case Preset::Sandstorm:
        set(P::BedGain, -9); set(P::BedHP, 1800); set(P::BedLP, 11000); set(P::BedMod, 0.2f); set(P::BedGust, 0.9f);
        set(P::WindGain, -3); set(P::WindFreq, 620); set(P::WindQ, 2.4f); set(P::WindGust, 0.9f); set(P::WindGustRate, 0.2f);
        set(P::WindLow, -12);
        set(P::GritGain, -6); set(P::GritRate, 2600); set(P::SandEq, 1);
        break;
    case Preset::ForestDrizzle:
        set(P::BedGain, -16); set(P::BedHP, 1000); set(P::BedLP, 6000); set(P::BedMod, 0.2f);
        set(P::LeafRate, 110); set(P::LeafGain, -10); set(P::LeafFLo, 650); set(P::LeafFHi, 2600); set(P::LeafRing, 0.006f);
        set(P::DripRate, 2.2f); set(P::DripGain, -12);
        set(P::WindGain, -22); set(P::WindFreq, 950); set(P::WindQ, 0.6f); set(P::WindGust, 0.5f); set(P::WindGustRate, 0.08f);
        set(P::WindLow, -34);
        break;
    case Preset::VillageRain:
        set(P::BedGain, -12); set(P::BedHP, 500); set(P::BedLP, 6500); set(P::BedMod, 0.2f);
        set(P::DropRate, 70); set(P::DropGain, -11); set(P::DropFLo, 1200); set(P::DropFHi, 5000);
        set(P::LeafRate, 30); set(P::LeafGain, -14); set(P::LeafFLo, 380); set(P::LeafFHi, 1400); set(P::LeafRing, 0.008f);
        set(P::DripRate, 1.3f); set(P::DripGain, -10);
        set(P::WindGain, -27); set(P::WindFreq, 350); set(P::WindQ, 0.7f); set(P::WindGust, 0.4f); set(P::WindGustRate, 0.07f);
        break;
    case Preset::CityDrizzle:
        set(P::BedGain, -15); set(P::BedHP, 1100); set(P::BedLP, 7000); set(P::BedMod, 0.2f);
        set(P::DropRate, 60); set(P::DropGain, -11); set(P::DropFLo, 800); set(P::DropFHi, 8500);
        set(P::DripRate, 0.5f); set(P::DripGain, -16);
        set(P::WindGain, -25); set(P::WindFreq, 330); set(P::WindQ, 0.7f); set(P::WindGust, 0.5f); set(P::WindGustRate, 0.06f);
        break;
    case Preset::Snow:
        set(P::BedGain, -18.3f); set(P::BedHP, 3000); set(P::BedLP, 11000); set(P::BedMod, 0.3f); set(P::BedGust, 0.7f);
        set(P::WindGain, -16.3f); set(P::WindFreq, 300); set(P::WindQ, 0.55f); set(P::WindGust, 0.45f); set(P::WindGustRate, 0.05f);
        set(P::WindLow, -26.3f);
        set(P::HollowGain, -14.3f);
        break;
    case Preset::Overcast:
        set(P::WindGain, -18); set(P::WindFreq, 260); set(P::WindQ, 0.6f); set(P::WindGust, 0.5f); set(P::WindGustRate, 0.05f);
        set(P::WindLow, -24);
        break;
    case Preset::Dust:
        set(P::WindGain, -21); set(P::WindFreq, 850); set(P::WindQ, 1.3f); set(P::WindGust, 0.35f); set(P::WindGustRate, 0.07f);
        set(P::WindLow, -32);
        set(P::GritGain, -24); set(P::GritRate, 250);
        break;
    default:
        break;
    }
    intensity = clampf(std::isfinite(intensity) ? intensity : 1.0f, 0.0f, 1.0f);
    float gi = std::pow(intensity, 0.8f);
    float ri = 0.3f + 0.7f * intensity;
    for (int i = 0; i < kNumParams; ++i) {
        if (kDef[i].kind == kGain) p[i] = (g[i] <= -200.0f) ? 0.0f : db(g[i]) * gi;
        else if (kDef[i].kind == kRate) p[i] *= (i == (int)Param::ThunderRate ? intensity : ri);
    }
}

// ------------------------------------------------------------------ lifecycle
Synth::Synth(float sampleRate, uint32_t seed) {
    rng_.s = seed ? seed : 0x9E3779B9u;
    fs_ = sampleRate > 8000.0f ? sampleRate : 48000.0f;
    cmd_.store(0);
    serial_.store(0);
    fadeSec_.store(4.0f);
    duckTarget_.store(0.0f);
    duckTau_.store(0.35f);
    master_.store(1.0f);
    muffleTarget_.store(0.0f);
    muffleTau_.store(1.0f);
    shelterDetailTarget_.store(1.f);
    widthTarget_.store(1.f);
    thunderReq_.store(0);
    thunderDist_.store(0.85f);
    thunderPan_.store(NAN);
    thunderAuto_.store(true);
    idle_.store(true);
    paramDirty_.store(0);
    float def[kNumParams];
    presetParams(Preset::Clear, 0.0f, def);
    for (int i = 0; i < kNumParams; ++i) {
        paramReq_[i].store(def[i]);
        paramGlide_[i].store(0.1f);
        paramTarget_[i].store(def[i]);
        paramLive_[i].store(def[i]);
    }
    reset();
}

void Synth::setSampleRate(float sampleRate) {
    fs_ = sampleRate > 8000.0f ? sampleRate : 48000.0f;
    reset();
}

void Synth::reset() {
    uint32_t keep = rng_.s;
    std::memset(&bedPinkL_, 0, sizeof(Pink)); std::memset(&bedPinkR_, 0, sizeof(Pink));
    Svf* svfs[] = {&bedHpL_, &bedHpR_, &bedLpL_, &bedLpR_, &windBpL_, &windBpR_, &windBp2L_, &windBp2R_,
                   &windLpL_, &windLpR_, &gritHpL_, &gritHpR_, &gritLpL_, &gritLpR_, &surfLpL_, &surfLpR_,
                   &mufL_, &mufR_, &hollowL_, &hollowR_, &sandEqL_, &sandEqR_};
    for (Svf* s : svfs) { std::memset(s, 0, sizeof(Svf)); s->set(1000.0f, 0.7f, fs_); }
    mufL_.set(kMuffleMaxHz, 0.6f, fs_); mufR_.set(kMuffleMaxHz, 0.6f, fs_);
    ImpactLayer* layers[] = {&drops_, &leaves_, &drips_, &wood_, &water_, &metal_, &roof_, &eaves_};
    for (ImpactLayer* l : layers) std::memset(l, 0, sizeof(ImpactLayer));
    auto seedRng = [](Rng& r, uint32_t s) { r.s = s ? s : 1u; };
    seedRng(coverRng_, keep ^ 0xA511E9B3u);
    seedRng(woodRng_, keep ^ 0x3C6EF372u);
    seedRng(waterRng_, keep ^ 0xDAA66D2Bu);
    seedRng(metalRng_, keep ^ 0x78DDE6E5u);
    std::memset(&windPinkL_, 0, sizeof(Pink)); std::memset(&windPinkR_, 0, sizeof(Pink));
    windBrownL_.y = windBrownR_.y = surfBL_.y = surfBR_.y = 0.0f;
    hollowPrev_ = 0.0f;
    Gust* gs[] = {&bedLfo_, &gust_, &gustR_, &flutter_, &hollowLfo_};
    for (Gust* g : gs) { g->target = g->s1 = g->s2 = 0.5f; g->timer = 0.0f; }
    std::memset(thunder_, 0, sizeof(thunder_));
    thunderCooldown_ = 8.0f;
    surfPh_[0] = 0.0f; surfPh_[1] = 0.45f;
    surfRate_[0] = 1.0f / 8.0f; surfRate_[1] = 1.0f / 9.5f;
    surfPrev_[0] = surfPrev_[1] = 0.0f;
    bedModPrev_ = 0.0f; gustPrevL_ = gustPrevR_ = 0.5f;
    dcxL_ = dcyL_ = dcxR_ = dcyR_ = 0.0f;
    presetParams(Preset::Clear, 0.0f, cur_);
    std::memcpy(from_, cur_, sizeof cur_);
    std::memcpy(to_, cur_, sizeof cur_);
    fadePos_ = fadeLen_ = 0.0f;
    for (int i = 0; i < kNumParams; ++i) glidePos_[i] = glideLen_[i] = 0.0f;
    anyGlide_ = false;
    lastCmd_ = cmd_.load();
    thunderSeen_ = thunderReq_.load();
    duck_ = duckTarget_.load();
    gain_ = master_.load();
    muffle_ = muffleTarget_.load();
    shelterDetail_ = shelterDetailTarget_.load();
    width_ = widthTarget_.load();
    lim_ = 1.0f;
    rng_.s = keep ? keep : 0x9E3779B9u;
    publishLive();
}

// ------------------------------------------------------------------ control (any thread)
void Synth::setPreset(Preset w, float intensity, float fadeSeconds) {
    if (!std::isfinite(intensity)) intensity = 1.0f;
    uint32_t iq = (uint32_t)std::lrint(clampf(intensity, 0.0f, 1.0f) * 65535.0f);
    uint32_t fq = 0xFFFFu;                                  // "use default fade"
    if (fadeSeconds >= 0.0f) fq = (uint32_t)std::lrint(clampf(fadeSeconds, 0.0f, 6553.0f) * 10.0f);
    uint32_t wi = (uint32_t)w < (uint32_t)Preset::Count ? (uint32_t)w : 0u;
    // control-side shadow of the new targets (same quantised intensity the audio thread will use)
    float p[kNumParams];
    presetParams((Preset)wi, (float)iq * (1.0f / 65535.0f), p);
    for (int i = 0; i < kNumParams; ++i) paramTarget_[i].store(p[i], std::memory_order_relaxed);
    // serial makes repeated identical commands distinguishable (the fade restarts)
    uint64_t serial = (uint64_t)((serial_.fetch_add(1, std::memory_order_relaxed) + 1u) & 0xFFFFFFu);
    cmd_.store((serial << 40) | ((uint64_t)wi << 32) | ((uint64_t)iq << 16) | fq, std::memory_order_release);
    // New epoch, empty edit mask: param edits made before this preset are discarded, later ones apply on top.
    paramDirty_.store(serial << kEpochShift, std::memory_order_release);
    idle_.store(false);
}
void Synth::setDefaultFade(float s) { fadeSec_.store(clampf(std::isfinite(s) ? s : 4.0f, 0.0f, 6553.0f)); }
void Synth::setDuck(float amount, float seconds) {
    duckTau_.store(clampf(std::isfinite(seconds) ? seconds : 0.35f, 0.005f, 30.0f));
    duckTarget_.store(std::isfinite(amount) ? clampf(amount, 0.0f, 1.0f) : 0.0f);
}
void Synth::setMasterGain(float g) { master_.store(std::isfinite(g) ? clampf(g, 0.0f, 4.0f) : 0.0f); }
void Synth::setMuffle(float amount, float seconds) {
    muffleTau_.store(clampf(std::isfinite(seconds) ? seconds : 1.0f, 0.005f, 30.0f));
    muffleTarget_.store(std::isfinite(amount) ? clampf(amount, 0.0f, 1.0f) : 0.0f);
}
void Synth::setShelterDetail(float g) { shelterDetailTarget_.store(std::isfinite(g) ? clampf(g, 0.f, 2.f) : 1.f); }
void Synth::setStereoWidth(float w) { widthTarget_.store(std::isfinite(w) ? clampf(w, 0.f, 2.f) : 1.f); }
void Synth::triggerThunder(float d, float pan) {
    thunderDist_.store(std::isfinite(d) ? clampf(d, 0.0f, 1.0f) : 0.85f);
    thunderPan_.store(std::isfinite(pan) ? clampf(pan, -1.0f, 1.0f) : NAN);
    thunderReq_.fetch_add(1, std::memory_order_release);
    idle_.store(false);
}
void Synth::setThunderAuto(bool on) { thunderAuto_.store(on); }

void Synth::setParam(Param p, float value, float glideSeconds) {
    int i = (int)p;
    if (i < 0 || i >= kNumParams) return;
    const ParamInfo& in = kInfo[i];
    float v = std::isfinite(value) ? clampf(value, in.min, in.max) : in.def;
    paramReq_[i].store(v, std::memory_order_relaxed);
    paramGlide_[i].store(std::isfinite(glideSeconds) ? clampf(glideSeconds, 0.0f, 60.0f) : 0.1f,
                         std::memory_order_relaxed);
    paramTarget_[i].store(v, std::memory_order_relaxed);
    paramDirty_.fetch_or(1ull << i, std::memory_order_release);
    idle_.store(false);
}
float Synth::getParam(Param p) const {
    int i = (int)p;
    return (i >= 0 && i < kNumParams) ? paramLive_[i].load(std::memory_order_relaxed) : 0.0f;
}
float Synth::paramTarget(Param p) const {
    int i = (int)p;
    return (i >= 0 && i < kNumParams) ? paramTarget_[i].load(std::memory_order_relaxed) : 0.0f;
}

// ------------------------------------------------------------------ macros
// Each macro owns a disjoint set of params. Its value is read from one "primary" param; setting it writes
// the primary absolutely and the secondary params relative to their current targets (so nudging a slider
// after a preset keeps that preset's character), falling back to a canonical value when the layer was off.
namespace {
constexpr float kGainCurve = 3.0f;                       // slider x -> gain x^3 (x = 0.5 ~ -18 dB)
inline float gainFromX(float x, float gmax) { x = clampf(x, 0, 1); return gmax * x * x * x; }
inline float xFromGain(float g, float gmax) { return g <= 0.0f ? 0.0f : clampf(std::pow(g / gmax, 1.0f / kGainCurve), 0, 1); }
inline float dropHiFromSize(float s) { return 9000.0f * std::pow(0.25f, clampf(s, 0, 1)); }
inline float sizeFromDropHi(float f) { return f <= 0.0f ? 0.5f : clampf(std::log(9000.0f / f) / std::log(4.0f), 0, 1); }
const float kWindLowMax = 0.398f;                        // -8 dB relative to the wind band
const float kHollowMax = 0.5f;                           // -6 dB
}  // namespace

float Synth::macroFrom(Macro m, const float* p) const {
    auto P = [&](Param k) { return p[(int)k]; };
    switch (m) {
    case Macro::RainIntensity: return xFromGain(P(Param::BedGain), 1.0f);
    case Macro::DropSize: return sizeFromDropHi(P(Param::DropFHi));
    case Macro::Concrete: return xFromGain(P(Param::DropGain), 1.0f);
    case Macro::Leaves: return xFromGain(P(Param::LeafGain), 1.0f);
    case Macro::Wood: return xFromGain(P(Param::WoodGain), 1.0f);
    case Macro::Water: return xFromGain(P(Param::WaterGain), 1.0f);
    case Macro::Metal: return xFromGain(P(Param::MetalGain), 1.0f);
    case Macro::WindSpeed: return xFromGain(P(Param::WindGain), 1.0f);
    case Macro::Gustiness: return clampf(P(Param::WindGust), 0, 1);
    case Macro::Whistle: return clampf((P(Param::WindQ) - 0.5f) / 2.5f, 0, 1);
    case Macro::SandGrit: return xFromGain(P(Param::GritGain), 1.0f);
    case Macro::Surf: return xFromGain(P(Param::SurfGain), 1.0f);
    case Macro::ThunderRate: return clampf(P(Param::ThunderRate), 0, 10);
    case Macro::ThunderDistance: return clampf(P(Param::ThunderNear) / 0.8f, 0, 1);
    case Macro::SnowHush: return xFromGain(P(Param::HollowGain), kHollowMax);
    case Macro::Muffle: return muffleTarget_.load(std::memory_order_relaxed);
    case Macro::ShelterDetail: return shelterDetailTarget_.load(std::memory_order_relaxed);
    case Macro::StereoWidth: return widthTarget_.load(std::memory_order_relaxed);
    case Macro::Master: return master_.load(std::memory_order_relaxed);
    default: return 0.0f;
    }
}

float Synth::macro(Macro m) const {
    float p[kNumParams];
    for (int i = 0; i < kNumParams; ++i) p[i] = paramLive_[i].load(std::memory_order_relaxed);
    return macroFrom(m, p);
}
float Synth::macroTarget(Macro m) const {
    float p[kNumParams];
    for (int i = 0; i < kNumParams; ++i) p[i] = paramTarget_[i].load(std::memory_order_relaxed);
    return macroFrom(m, p);
}

void Synth::setMacro(Macro m, float x) {
    if ((int)m < 0 || (int)m >= kNumMacros) return;
    const MacroInfo& mi = kMacroInfo[(int)m];
    if (!std::isfinite(x)) x = mi.def;
    x = clampf(x, mi.min, mi.max);
    const float old = macroTarget(m);
    auto T = [&](Param k) { return paramTarget_[(int)k].load(std::memory_order_relaxed); };
    auto S = [&](Param k, float v) { setParam(k, v); };
    // secondary param: scale relative to the target when the macro was "on", else use the canonical value
    auto rel = [&](Param k, float fNew, float fOld, float canonical) {
        float cur = T(k);
        S(k, (fOld > 1e-4f && cur > 0.0f) ? cur * (fNew / fOld) : canonical);
    };
    switch (m) {
    case Macro::RainIntensity: {
        S(Param::BedGain, gainFromX(x, 1.0f));
        rel(Param::DropRate, x, old, 30.0f + 470.0f * x);
        rel(Param::LeafRate, x, old, 15.0f + 185.0f * x);
        rel(Param::WoodRate, x, old, 10.0f + 140.0f * x);
        rel(Param::WaterRate, x, old, 20.0f + 380.0f * x);
        rel(Param::MetalRate, x, old, 4.0f + 60.0f * x);
        rel(Param::DripRate, x, old, 0.3f + 2.2f * x);
        break;
    }
    case Macro::DropSize: {
        const float hi = dropHiFromSize(x), k = hi / dropHiFromSize(old);
        S(Param::DropFHi, hi);
        S(Param::DropFLo, T(Param::DropFLo) * k);
        S(Param::LeafFLo, T(Param::LeafFLo) * k);
        S(Param::LeafFHi, T(Param::LeafFHi) * k);
        break;
    }
    case Macro::Concrete: case Macro::Leaves: case Macro::Wood: case Macro::Water: case Macro::Metal: {
        // gain is owned by the surface; if its impact rate was zero, start it at the canonical rate for the
        // current rain intensity (rates belong to RainIntensity, which reads only BedGain)
        static const struct { Param gain, rate; float base, slope; } kSurf[5] = {
            {Param::DropGain, Param::DropRate, 30.0f, 470.0f}, {Param::LeafGain, Param::LeafRate, 15.0f, 185.0f},
            {Param::WoodGain, Param::WoodRate, 10.0f, 140.0f}, {Param::WaterGain, Param::WaterRate, 20.0f, 380.0f},
            {Param::MetalGain, Param::MetalRate, 4.0f, 60.0f}};
        const auto& sf = kSurf[(int)m - (int)Macro::Concrete];
        S(sf.gain, gainFromX(x, 1.0f));
        if (x > 0.0f && T(sf.rate) <= 0.0f) {
            const float rx = macroTarget(Macro::RainIntensity);
            S(sf.rate, sf.base + sf.slope * (rx > 0.0f ? rx : 0.5f));
        }
        break;
    }
    case Macro::WindSpeed: {
        S(Param::WindGain, gainFromX(x, 1.0f));
        const float lo = T(Param::WindLow);
        S(Param::WindLow, (old > 1e-4f && lo > 0.0f) ? lo * std::pow(x / old, kGainCurve) : gainFromX(x, kWindLowMax));
        S(Param::WindFreq, T(Param::WindFreq) * (250.0f + 450.0f * x) / (250.0f + 450.0f * old));
        break;
    }
    case Macro::Gustiness: {
        S(Param::WindGust, x);
        S(Param::WindGustRate, T(Param::WindGustRate) * (0.04f + 0.18f * x) / (0.04f + 0.18f * old));
        rel(Param::BedGust, x, old, 0.7f * x);
        break;
    }
    case Macro::Whistle: S(Param::WindQ, 0.5f + 2.5f * x); break;
    case Macro::SandGrit: {
        S(Param::GritGain, gainFromX(x, 1.0f));
        rel(Param::GritRate, x, old, 150.0f + 2850.0f * x);
        S(Param::SandEq, clampf((x - 0.4f) * 2.5f, 0.0f, 1.0f));
        break;
    }
    case Macro::Surf: S(Param::SurfGain, gainFromX(x, 1.0f)); break;
    case Macro::ThunderRate: {
        S(Param::ThunderRate, x);
        if (x <= 0.0f) S(Param::ThunderGain, 0.0f);
        else if (T(Param::ThunderGain) <= 0.0f) S(Param::ThunderGain, db(-2.0f));
        break;
    }
    case Macro::ThunderDistance: {
        const float nearD = 0.8f * x;
        S(Param::ThunderNear, nearD);
        S(Param::ThunderSpread, std::fmin(0.45f, 1.0f - nearD));
        break;
    }
    case Macro::SnowHush: S(Param::HollowGain, gainFromX(x, kHollowMax)); break;
    case Macro::Muffle: setMuffle(x, 0.15f); break;
    case Macro::ShelterDetail: setShelterDetail(x); break;
    case Macro::StereoWidth: setStereoWidth(x); break;
    case Macro::Master: setMasterGain(x); break;
    default: break;
    }
}

// ------------------------------------------------------------------ serialize
namespace {
void fmtFloat(char* buf, size_t n, float v) {
    std::snprintf(buf, n, "%.9g", (double)v);
    for (char* c = buf; *c; ++c) if (*c == ',') *c = '.';       // locale-proof
}
bool parseFloat(const char* s, size_t len, float* out) {
    char tmp[48];
    if (len == 0 || len >= sizeof tmp) return false;
    std::memcpy(tmp, s, len);
    tmp[len] = 0;
    const char* lp = std::localeconv()->decimal_point;
    const char point = (lp && lp[0]) ? lp[0] : '.';
    for (char* c = tmp; *c; ++c) {
        if (*c == '.') *c = point;
        else if (!((*c >= '0' && *c <= '9') || *c == '-' || *c == '+' || *c == 'e' || *c == 'E')) return false;
    }
    char* end = nullptr;
    float v = std::strtof(tmp, &end);
    if (end != tmp + len || !std::isfinite(v)) return false;
    *out = v;
    return true;
}
}  // namespace

std::string Synth::serialize() const {
    std::string s = "v1";
    char num[48];
    for (int i = 0; i < kNumParams; ++i) {
        float v = paramTarget_[i].load(std::memory_order_relaxed);
        if (v == kInfo[i].def) continue;
        fmtFloat(num, sizeof num, v);
        s += ','; s += kInfo[i].name; s += ':'; s += num;
    }
    const struct { Macro m; float v; } out[] = {
        {Macro::Muffle, muffleTarget_.load()}, {Macro::ShelterDetail, shelterDetailTarget_.load()},
        {Macro::StereoWidth, widthTarget_.load()}, {Macro::Master, master_.load()}};
    for (const auto& o : out) {
        if (o.v == kMacroInfo[(int)o.m].def) continue;
        fmtFloat(num, sizeof num, o.v);
        s += ','; s += kMacroInfo[(int)o.m].name; s += ':'; s += num;
    }
    return s;
}

bool Synth::deserialize(const char* text, float glide) {
    if (!text) return false;
    while (*text == '#' || *text == ' ') ++text;
    // preset link: "p=HeavyStorm" or "p=HeavyStorm&i=0.8"
    if (text[0] == 'p' && text[1] == '=') {
        const char* name = text + 2;
        const char* amp = std::strchr(name, '&');
        size_t nlen = amp ? (size_t)(amp - name) : std::strlen(name);
        char nb[32];
        if (nlen == 0 || nlen >= sizeof nb) return false;
        std::memcpy(nb, name, nlen); nb[nlen] = 0;
        Preset p;
        if (!presetFromName(nb, &p)) return false;
        float inten = 1.0f;
        if (amp && amp[1] == 'i' && amp[2] == '=') {
            if (!parseFloat(amp + 3, std::strlen(amp + 3), &inten)) return false;
        }
        setPreset(p, inten, glide);
        return true;
    }
    if (std::strncmp(text, "v1", 2) != 0 || (text[2] != 0 && text[2] != ',')) return false;
    float vals[kNumParams];
    for (int i = 0; i < kNumParams; ++i) vals[i] = kInfo[i].def;
    float outs[4] = {0.0f, 1.0f, 1.0f, 1.0f};   // muffle, shelter, width, master
    const char* s = text + 2;
    while (*s == ',') {
        ++s;
        const char* colon = std::strchr(s, ':');
        if (!colon) return false;
        const char* end = std::strchr(colon, ',');
        if (!end) end = colon + std::strlen(colon);
        char key[32];
        size_t klen = (size_t)(colon - s);
        if (klen == 0 || klen >= sizeof key) return false;
        std::memcpy(key, s, klen); key[klen] = 0;
        float v;
        if (!parseFloat(colon + 1, (size_t)(end - colon - 1), &v)) return false;
        Param p; Macro m;
        if (paramFromName(key, &p)) vals[(int)p] = v;
        else if (macroFromName(key, &m) && m >= Macro::Muffle) outs[(int)m - (int)Macro::Muffle] = v;
        // unknown keys are ignored (forward compatibility)
        s = end;
    }
    if (*s) return false;
    for (int i = 0; i < kNumParams; ++i) setParam((Param)i, vals[i], glide);
    setMuffle(outs[0], 0.15f);
    setShelterDetail(outs[1]);
    setStereoWidth(outs[2]);
    setMasterGain(outs[3]);
    return true;
}

// ------------------------------------------------------------------ audio thread
void Synth::pollControls() {
    // Take the param edits first, then the preset command. setPreset() stores its command before it opens a new
    // edit epoch, so an edit mask from epoch e guarantees that command e is visible here. Edits apply only when
    // their epoch matches the command in effect: older edits were superseded by that preset.
    uint64_t mask = 0;
    if (paramDirty_.load(std::memory_order_relaxed) & kEditMask)
        mask = paramDirty_.fetch_and(~kEditMask, std::memory_order_acquire);
    uint64_t c = cmd_.load(std::memory_order_acquire);
    if (c != lastCmd_) {
        lastCmd_ = c;
        int w = (int)((c >> 32) & 0xFF);
        if (w >= kNumPresets) w = 0;
        float inten = (float)((c >> 16) & 0xFFFF) * (1.0f / 65535.0f);
        uint32_t fq = (uint32_t)(c & 0xFFFF);
        float fade = fq == 0xFFFFu ? fadeSec_.load(std::memory_order_relaxed) : (float)fq * 0.1f;
        retarget((Preset)w, inten, fade);
    }
    if ((mask & kEditMask) && (mask >> kEpochShift) == (c >> 40)) {
        // Layers whose target was silent before these edits: a morph into silence keeps their old shape
        // (filters, pitches) in to_, while paramTarget_ already holds the new preset's shape.
        bool wasSilent[gCount];
        for (int g = 0; g < gCount; ++g) {
            float sum = 0.0f;
            for (int i = 0; i < kNumParams; ++i) if (kDef[i].group == g && kDef[i].kind == kGain) sum += to_[i];
            wasSilent[g] = sum < 1e-6f;
        }
        for (int i = 0; i < kNumParams; ++i) {
            if (!(mask & (1ull << i))) continue;
            from_[i] = cur_[i];
            to_[i] = paramReq_[i].load(std::memory_order_relaxed);
            glideLen_[i] = paramGlide_[i].load(std::memory_order_relaxed);
            glidePos_[i] = 0.0f;
            anyGlide_ = true;
            if (glideLen_[i] <= 0.0f) { cur_[i] = from_[i] = to_[i]; glidePos_[i] = glideLen_[i] = 0.0f; }
        }
        // When an edit makes such a layer audible again, give it the shape that paramTarget()/serialize()
        // report, so a shared settings string reproduces what is heard. Snap while it is still silent.
        for (int g = 0; g < gCount; ++g) {
            if (!wasSilent[g]) continue;
            float tgt = 0.0f, now = 0.0f;
            for (int i = 0; i < kNumParams; ++i)
                if (kDef[i].group == g && kDef[i].kind == kGain) { tgt += to_[i]; now += cur_[i]; }
            if (tgt < 1e-6f) continue;
            for (int i = 0; i < kNumParams; ++i) {
                if (kDef[i].group != g || kDef[i].kind == kGain || kDef[i].kind == kRate || (mask & (1ull << i))) continue;
                const float want = paramTarget_[i].load(std::memory_order_relaxed);
                if (to_[i] == want) continue;
                from_[i] = cur_[i];
                to_[i] = want;
                if (now < 1e-6f) { cur_[i] = from_[i] = want; glidePos_[i] = glideLen_[i] = 0.0f; }
                else { glidePos_[i] = 0.0f; glideLen_[i] = 0.1f; anyGlide_ = true; }
            }
        }
    }
    uint32_t t = thunderReq_.load(std::memory_order_acquire);
    if (t != thunderSeen_) {
        thunderSeen_ = t;
        startThunder(thunderDist_.load(std::memory_order_relaxed), thunderPan_.load(std::memory_order_relaxed));
    }
}

void Synth::retarget(Preset w, float intensity, float fadeSec) {
    std::memcpy(from_, cur_, sizeof cur_);
    presetParams(w, intensity, to_);
    for (int i = 0; i < kNumParams; ++i) glidePos_[i] = glideLen_[i] = 0.0f;
    anyGlide_ = false;
    // A layer that is silent on one side of the morph should not sweep its filters/pitches:
    // copy its shape parameters from the audible side (gains and rates still morph).
    for (int g = 0; g < gCount; ++g) {
        float gf = 0.0f, gt = 0.0f;
        for (int i = 0; i < kNumParams; ++i)
            if (kDef[i].group == g && kDef[i].kind == kGain) { gf += from_[i]; gt += to_[i]; }
        for (int i = 0; i < kNumParams; ++i) {
            if (kDef[i].group != g || kDef[i].kind == kGain || kDef[i].kind == kRate) continue;
            if (gf < 1e-6f) from_[i] = cur_[i] = to_[i];
            else if (gt < 1e-6f) to_[i] = from_[i];
        }
    }
    fadeLen_ = fadeSec;
    fadePos_ = 0.0f;
    if (fadeLen_ <= 0.0f) std::memcpy(cur_, to_, sizeof cur_);
}

namespace {
inline float morph(Kind kind, float a, float b, float t) {
    switch (kind) {
    case kGain:
        // both audible: constant dB/s glide; from/to silence: linear amplitude
        return (a > 1e-5f && b > 1e-5f) ? a * std::pow(b / a, t) : a + (b - a) * t;
    case kFreq: return (a > 0.0f && b > 0.0f) ? a * std::pow(b / a, t) : a + (b - a) * t;
    default: return a + (b - a) * t;
    }
}
}  // namespace

void Synth::advanceFade(int n) {
    if (fadePos_ < fadeLen_) {
        fadePos_ += (float)n / fs_;
        float t = fadeLen_ > 0.0f ? smoothstep(fadePos_ / fadeLen_) : 1.0f;
        for (int i = 0; i < kNumParams; ++i) cur_[i] = morph(kDef[i].kind, from_[i], to_[i], t);
        if (fadePos_ >= fadeLen_) std::memcpy(cur_, to_, sizeof cur_);
    }
    if (anyGlide_) {
        bool still = false;
        const float dt = (float)n / fs_;
        for (int i = 0; i < kNumParams; ++i) {
            if (glideLen_[i] <= 0.0f) continue;
            glidePos_[i] += dt;
            if (glidePos_[i] >= glideLen_[i]) {
                cur_[i] = from_[i] = to_[i];
                glidePos_[i] = glideLen_[i] = 0.0f;
            } else {
                cur_[i] = morph(kDef[i].kind, from_[i], to_[i], smoothstep(glidePos_[i] / glideLen_[i]));
                still = true;
            }
        }
        anyGlide_ = still;
    }
}

void Synth::publishLive() {
    for (int i = 0; i < kNumParams; ++i) paramLive_[i].store(cur_[i], std::memory_order_relaxed);
}

void Synth::startThunder(float d, float pan) {
    ThunderVoice* T = nullptr;
    for (int i = 0; i < kThunderVoices; ++i) if (!thunder_[i].active) { T = &thunder_[i]; break; }
    if (!T) return;  // all busy: drop the request rather than cutting a roll (would click)
    std::memset(T, 0, sizeof *T);
    d = clampf(d, 0.0f, 1.0f);
    Rng& r = rng_;
    T->nb = 3 + (int)(r.uni() * 4.0f);
    if (T->nb > 6) T->nb = 6;
    float spread = 0.6f + 2.4f * d;
    float maxEnd = 0.0f;
    for (int k = 0; k < T->nb; ++k) {
        float on = (k == 0) ? 0.0f : r.uni() * spread;
        float atk = (0.04f + 0.5f * d) * (0.5f + r.uni());
        float dec = (0.5f + 1.8f * d) * (0.6f + 0.8f * r.uni());
        T->on[k] = on * fs_;
        T->amp[k] = (k == 0) ? 1.0f : 0.35f + 0.65f * r.uni();
        T->atkC[k] = 1.0f - std::exp(-1.0f / (atk * fs_));
        T->decM[k] = std::exp(-1.0f / (dec * fs_));
        T->dec[k] = 1.0f;
        float end = on + 3.0f * atk + 8.0f * dec;   // envelope < -70 dB by then
        if (end > maxEnd) maxEnd = end;
    }
    if (maxEnd > 20.0f) maxEnd = 20.0f;
    T->len = (int32_t)(maxEnd * fs_);
    T->rel = (int32_t)(0.4f * fs_);                 // final release ramp: never ends with a step
    T->fc = 1200.0f - 900.0f * d;
    T->fcEnd = 85.0f;
    T->fcCoef = 1.2f;  // seconds
    float g = cur_[(int)Param::ThunderGain] > 0.0f ? cur_[(int)Param::ThunderGain] : db(-3.0f);
    T->gain = g * (1.25f - 0.6f * d) * kThunderNorm;
    // from the strike's side when known (distant rolls spread wider across the sky), else anywhere
    float p = std::isfinite(pan) ? 0.5f + (0.42f - 0.12f * d) * pan + 0.06f * r.bi() : 0.15f + 0.7f * r.uni();
    p = clampf(p, 0.05f, 0.95f);
    T->panL = std::cos(p * 0.5f * kPi) * 1.2f;
    T->panR = std::sin(p * 0.5f * kPi) * 1.2f;
    // Crack/clap only for strikes nearer than d = 0.5; strength and brightness fall with distance.
    const float nearAmt = d < 0.5f ? 1.0f - d / 0.5f : 0.0f;
    T->crack = nearAmt * std::sqrt(nearAmt) * kCrackNorm;
    if (T->crack > 0.0f) {
        // per-strike variation: +-1.5 dB level, +-6% brightness, +-12% echo timing
        T->crack *= db(1.5f * r.bi());
        const float cVar = 1.0f + 0.06f * r.bi(), tVar = 1.0f + 0.12f * r.bi();
        const float onC[4] = {0.0f, (0.012f + 0.03f * r.uni()) * tVar, (0.09f + 0.07f * r.uni()) * tVar, (0.21f + 0.12f * r.uni()) * tVar};
        const float ampC[4] = {1.0f, 0.45f + 0.3f * r.uni(), 0.4f, 0.22f};
        float cEnd = 0.0f;
        for (int k = 0; k < 4; ++k) {
            float atk = (k < 2 ? 0.0004f + 0.004f * d : 0.003f);       // near: ~0.5 ms leading edge
            float dec = (k < 2 ? 0.03f + 0.06f * d : 0.07f) * (0.8f + 0.4f * r.uni());
            T->cOn[k] = onC[k] * fs_;
            T->cAmp[k] = ampC[k];
            T->cAtkC[k] = 1.0f - std::exp(-1.0f / (atk * fs_));
            T->cDecM[k] = std::exp(-1.0f / (dec * fs_));
            T->cDec[k] = 1.0f;
            float end = onC[k] + 9.0f * dec;
            if (end > cEnd) cEnd = end;
        }
        T->crackLen = (int32_t)(cEnd * fs_);
        float cf = (6500.0f - 7000.0f * d) * cVar;
        T->crHp.set(150.0f, 0.6f, fs_);
        T->crLp.set(cf, 0.6f, fs_);
        T->slapLp.set(0.4f * cf, 0.6f, fs_);
    }
    T->lpL.set(T->fc, 0.8f, fs_); T->lpR.set(T->fc, 0.8f, fs_);
    T->subL.set(55.0f, 0.7f, fs_); T->subR.set(55.0f, 0.7f, fs_);
    T->active = true;
    thunderCooldown_ = 12.0f;
}

void Synth::discardTransientEvents() {
    thunderSeen_ = thunderReq_.load(std::memory_order_acquire);
    ImpactLayer* impacts[] = {&drops_, &leaves_, &drips_, &wood_, &water_, &metal_, &roof_, &eaves_};
    for (auto* layer : impacts) for (auto& voice : layer->voices) voice.life = 0;
    for (auto& voice : thunder_) voice.active = false;
}

void Synth::render(float* out, uint32_t frames) {
    if (!out) return;
#if STORMSYNTH_FTZ
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(csr | 0x8040);  // FTZ | DAZ: no denormal stalls in decaying filters
#endif
    while (frames > 0) {
        int n = frames > (uint32_t)kChunk ? kChunk : (int)frames;
        pollControls();
        advanceFade(n);
        publishLive();
        processChunk(out, n);
#if !STORMSYNTH_FTZ
        flushDenormals();
#endif
        out += 2 * n;
        frames -= (uint32_t)n;
    }
#if STORMSYNTH_FTZ
    _mm_setcsr(csr);
#endif
}

// Without hardware flush-to-zero, decaying excitations and filter states would spend thousands of samples in
// the (very slow) denormal range. Zero anything far below audibility once per block; slow decays are caught
// long before they get there, fast ones pass through the range within a few samples.
void Synth::flushDenormals() {
    constexpr float kTiny = 1e-25f;
    auto z = [](float& x) { if (std::fabs(x) < kTiny) x = 0.0f; };
    ImpactLayer* layers[] = {&drops_, &leaves_, &drips_, &wood_, &water_, &metal_, &roof_, &eaves_};
    for (ImpactLayer* l : layers)
        for (Voice& v : l->voices) {
            if (v.life <= 0) continue;
            z(v.tAmp); z(v.bAmp); z(v.y1); z(v.y2);
        }
    Svf* svfs[] = {&bedHpL_, &bedHpR_, &bedLpL_, &bedLpR_, &windBpL_, &windBpR_, &windBp2L_, &windBp2R_,
                   &windLpL_, &windLpR_, &gritHpL_, &gritHpR_, &gritLpL_, &gritLpR_, &surfLpL_, &surfLpR_,
                   &mufL_, &mufR_, &hollowL_, &hollowR_, &sandEqL_, &sandEqR_};
    for (Svf* f : svfs) { z(f->ic1); z(f->ic2); }
    for (ThunderVoice& T : thunder_) {
        if (!T.active) continue;
        Svf* tf[] = {&T.lpL, &T.lpR, &T.subL, &T.subR, &T.crHp, &T.crLp, &T.slapLp};
        for (Svf* f : tf) { z(f->ic1); z(f->ic2); }
        for (int k = 0; k < 6; ++k) z(T.dec[k]);
        for (int k = 0; k < 4; ++k) z(T.cDec[k]);
    }
    z(dcxL_); z(dcyL_); z(dcxR_); z(dcyR_);
}

void Synth::processChunk(float* out, int n) {
    const float fs = fs_;
    const float dt = (float)n / fs;
    const float* P = cur_;
    Rng& r = rng_;
    using Q = Param;
#define SP(name) P[(int)Q::name]

    const float gTarget = master_.load(std::memory_order_relaxed);
    const float dTarget = duckTarget_.load(std::memory_order_relaxed);
    const float detailTarget = shelterDetailTarget_.load(std::memory_order_relaxed);
    const float wTarget = widthTarget_.load(std::memory_order_relaxed);
    const double detailC = 1.0 - std::exp(-1.0 / (0.08 * fs));
    const float gC = 1.0f - std::exp(-1.0f / (0.08f * fs));
    const float dC = 1.0f - std::exp(-1.0f / (duckTau_.load(std::memory_order_relaxed) * fs));

    bool thunderOn = false;
    for (int i = 0; i < kThunderVoices; ++i) thunderOn = thunderOn || thunder_[i].active;
    const bool fading = fadePos_ < fadeLen_ || anyGlide_;
    const bool anyLayer = SP(BedGain) > 0 || SP(DropGain) > 0 || SP(LeafGain) > 0 || SP(DripGain) > 0 ||
                          SP(WindGain) > 0 || SP(WindLow) > 0 || SP(GritGain) > 0 || SP(SurfGain) > 0 ||
                          SP(HollowGain) > 0 || SP(WoodGain) > 0 || SP(WaterGain) > 0 || SP(MetalGain) > 0;
    const bool tails = thunderOn || drops_.active() || leaves_.active() || drips_.active() ||
                       wood_.active() || water_.active() || metal_.active() || roof_.active() || eaves_.active();
    if (!anyLayer && !tails && !fading) {
        // Publish "idle", then re-check the mailboxes: a control call that raced with this block has either
        // already been seen here or its own idle_ = false lands after this store (seq_cst on both sides).
        idle_.store(true);
        if (cmd_.load() != lastCmd_ || (paramDirty_.load() & kEditMask) || thunderReq_.load() != thunderSeen_)
            idle_.store(false);
    } else {
        idle_.store(false, std::memory_order_relaxed);
    }

    // Fully muted (ducked to 0, master 0): skip synthesis; fades keep advancing in render().
    if (gain_ * (1.0f - duck_) < 1e-6f && gTarget * (1.0f - dTarget) < 1e-6f) {
        gain_ = gTarget; duck_ = dTarget; shelterDetail_ = detailTarget; width_ = wTarget;
        // An event that becomes inaudible belongs to the past: don't replay it when sound returns.
        if (tails) {
            ImpactLayer* impacts[] = {&drops_, &leaves_, &drips_, &wood_, &water_, &metal_, &roof_, &eaves_};
            for (auto* layer : impacts) for (auto& voice : layer->voices) voice.life = 0;
            for (auto& voice : thunder_) voice.active = false;
        }
        std::memset(out, 0, sizeof(float) * 2 * n);
        return;
    }
    if (!anyLayer && !tails) {
        width_ = wTarget;
        for (int i = 0; i < n; ++i) {
            gain_ += (gTarget - gain_) * gC; duck_ += (dTarget - duck_) * dC;
            shelterDetail_ += (detailTarget - shelterDetail_) * detailC;
            if (std::fabs(detailTarget - shelterDetail_) < 1e-6) shelterDetail_ = detailTarget;
        }
        dcxL_ = dcyL_ = dcxR_ = dcyR_ = 0.0f;
        std::memset(out, 0, sizeof(float) * 2 * n);
        return;
    }

    float* L = bufL_;
    float* R = bufR_;
    std::memset(L, 0, sizeof(float) * n);
    std::memset(R, 0, sizeof(float) * n);

    // ---- shared gust state (wind, rain sheets, grit) ----
    const float gustRate = SP(WindGustRate);
    gust_.step(dt, gustRate, r);
    gustR_.step(dt, gustRate * 1.13f, r);
    flutter_.step(dt, gustRate * 6.0f, r);
    float fl = (flutter_.s2 - 0.5f) * 0.25f;
    float gL1 = clampf(0.75f * gust_.s2 + 0.25f * gustR_.s2 + fl, 0.0f, 1.2f);
    float gR1 = clampf(0.25f * gust_.s2 + 0.75f * gustR_.s2 + fl, 0.0f, 1.2f);
    float gL0 = gustPrevL_, gR0 = gustPrevR_;
    gustPrevL_ = gL1; gustPrevR_ = gR1;
    const float inv = 1.0f / (float)n;
    // Sand: bed hiss and grit are summed into a side buffer that gets one 3.2 kHz bell (see kSandEq*).
    const float sandEq = SP(SandEq);
    float sandL[kChunk], sandR[kChunk];
    float* HL = L;
    float* HR = R;
    if (sandEq > 0.0f) {
        std::memset(sandL, 0, sizeof(float) * n); std::memset(sandR, 0, sizeof(float) * n);
        HL = sandL; HR = sandR;
    }

    // ---- rain bed ----
    if (SP(BedGain) > 0.0f) {
        bedLfo_.step(dt, 0.07f, r);
        float m = 1.0f + SP(BedMod) * (bedLfo_.s2 - 0.5f) * 2.0f;
        float gb = (1.0f - SP(BedGust)) + SP(BedGust) * 1.6f * 0.5f * (gL1 + gR1);
        float target = SP(BedGain) * kBedNorm * m * gb;
        float g0 = bedModPrev_, gStep = (target - g0) * inv;
        bedModPrev_ = target;
        bedHpL_.set(SP(BedHP), 0.6f, fs); bedHpR_.set(SP(BedHP), 0.6f, fs);
        bedLpL_.set(SP(BedLP), 0.6f, fs); bedLpR_.set(SP(BedLP), 0.6f, fs);
        for (int i = 0; i < n; ++i) {
            float g = g0 + gStep * (float)(i + 1);
            HL[i] += bedLpL_.lp(bedHpL_.hp(bedPinkL_.tick(r.bi()))) * g;
            HR[i] += bedLpR_.lp(bedHpR_.hp(bedPinkR_.tick(r.bi()))) * g;
        }
    } else {
        bedModPrev_ = 0.0f;
    }

    // ---- impacts ----
    if (SP(DropGain) > 0.0f && SP(DropRate) > 0.0f) {
        int k = poisson(r, SP(DropRate) * dt);
        for (int j = 0; j < k; ++j)
            // rain on hard ground is a dry broadband tick: a very short ring and no bubble tones
            drops_.spawn(r, fs, n, SP(DropGain) * kDropNorm, SP(DropFLo), SP(DropFHi), SP(DropRing),
                         0.0f, 0.00025f, 0.35f);
    }
    if (SP(LeafGain) > 0.0f && SP(LeafRate) > 0.0f) {
        int k = poisson(r, SP(LeafRate) * dt);
        for (int j = 0; j < k; ++j)
            leaves_.spawn(r, fs, n, SP(LeafGain) * kLeafNorm, SP(LeafFLo), SP(LeafFHi), SP(LeafRing), 0.0f, 0.0004f,
                          1.0f);
    }
    if (SP(DripGain) > 0.0f && SP(DripRate) > 0.0f) {
        int k = poisson(r, SP(DripRate) * dt);
        for (int j = 0; j < k; ++j)
            drips_.spawn(r, fs, n, SP(DripGain) * kDripNorm, 1400.0f, 4200.0f, 0.0016f, 0.0f, 0.0006f, 0.9f);   // soft tap
    }
    drops_.process(L, R, n, r);
    leaves_.process(L, R, n, r);
    drips_.process(L, R, n, r);

    // optional surfaces, each on its own random stream
    if (SP(WoodGain) > 0.0f && SP(WoodRate) > 0.0f) {      // hollow low knocks on planks and roofs
        int k = poisson(woodRng_, SP(WoodRate) * dt);
        for (int j = 0; j < k; ++j)
            wood_.spawn(woodRng_, fs, n, SP(WoodGain) * kWoodNorm, 260.0f, 1100.0f, 0.009f, 0.0f, 0.0005f, 1.0f);
    }
    if (SP(WaterGain) > 0.0f && SP(WaterRate) > 0.0f) {    // splash tick plus a rising bubble on most drops
        int k = poisson(waterRng_, SP(WaterRate) * dt);
        for (int j = 0; j < k; ++j)
            water_.spawn(waterRng_, fs, n, SP(WaterGain) * kWaterNorm, 1500.0f, 5000.0f, 0.0004f, 0.65f, 0.0002f, 0.6f);
    }
    if (SP(MetalGain) > 0.0f && SP(MetalRate) > 0.0f) {    // bright, long-ringing tinks
        int k = poisson(metalRng_, SP(MetalRate) * dt);
        for (int j = 0; j < k; ++j)
            metal_.spawn(metalRng_, fs, n, SP(MetalGain) * kMetalNorm, 2400.0f, 8500.0f, 0.025f, 0.0f, 0.00012f, 1.0f);
    }
    wood_.process(L, R, n, woodRng_);
    water_.process(L, R, n, waterRng_);
    metal_.process(L, R, n, metalRng_);

    // ---- wind ----
    if (SP(WindGain) > 0.0f || SP(WindLow) > 0.0f || SP(HollowGain) > 0.0f) {
        // Hollow mid wind: the wind's pink noise through a low-Q band-pass whose centre drifts ~350-650 Hz
        // over tens of seconds (random targets, never periodic); Q < 1 keeps it breathy, no whistle.
        float h0 = hollowPrev_, hs = 0.0f;
        const bool hollow = SP(HollowGain) > 0.0f;
        if (hollow) {
            hollowLfo_.step(dt, 0.035f, r);
            const float m = hollowLfo_.s2;
            const float fc = 320.0f + 340.0f * m;
            hollowL_.set(fc, 0.9f, fs); hollowR_.set(fc * 1.09f, 0.9f, fs);
            const float target = SP(HollowGain) * kHollowNorm * (0.7f + 0.3f * m) * (0.85f + 0.15f * 0.5f * (gL1 + gR1));
            hs = (target - h0) * inv;
            hollowPrev_ = target;
        } else {
            hollowPrev_ = 0.0f;
        }
        const float depth = SP(WindGust);
        auto env = [&](float g) { return (1.0f - depth) + depth * g * 1.67f; };
        float eL0 = env(gL0), eL1 = env(gL1), eR0 = env(gR0), eR1 = env(gR1);
        float fcL = SP(WindFreq) * (0.65f + 0.7f * gL1), fcR = SP(WindFreq) * (0.65f + 0.7f * gR1);
        windBpL_.set(fcL, SP(WindQ), fs); windBpR_.set(fcR, SP(WindQ), fs);
        windBp2L_.set(fcL * 2.3f, SP(WindQ) * 1.6f, fs); windBp2R_.set(fcR * 2.3f, SP(WindQ) * 1.6f, fs);
        windLpL_.set(60.0f + 220.0f * gL1, 0.7f, fs); windLpR_.set(60.0f + 220.0f * gR1, 0.7f, fs);
        const float wg = SP(WindGain) * kWindNorm, lg = SP(WindLow) * kWindLowNorm;
        const float sL = (eL1 - eL0) * inv, sR = (eR1 - eR0) * inv;
        const float q2 = SP(WindQ) > 1.2f ? 0.35f : 0.2f;
        for (int i = 0; i < n; ++i) {
            float eL = eL0 + sL * (float)(i + 1), eR = eR0 + sR * (float)(i + 1);
            float pl = windPinkL_.tick(r.bi()), pr = windPinkR_.tick(r.bi());
            float wl = windBpL_.bpn(pl) + q2 * windBp2L_.bpn(pl);
            float wr = windBpR_.bpn(pr) + q2 * windBp2R_.bpn(pr);
            float rl = windLpL_.lp(windBrownL_.tick(r.bi()));
            float rr = windLpR_.lp(windBrownR_.tick(r.bi()));
            L[i] += (wl * wg + rl * lg * eL) * eL;
            R[i] += (wr * wg + rr * lg * eR) * eR;
            if (hollow) {
                const float h = h0 + hs * (float)(i + 1);
                L[i] += hollowL_.bpn(pl) * h;
                R[i] += hollowR_.bpn(pr) * h;
            }
        }
    } else {
        hollowPrev_ = 0.0f;
    }

    // ---- grit (sand / dust particles) ----
    if (SP(GritGain) > 0.0f && SP(GritRate) > 0.0f) {
        float p = clampf(SP(GritRate) / fs, 0.0f, 0.5f);
        gritHpL_.set(2800.0f, 0.7f, fs); gritHpR_.set(2800.0f, 0.7f, fs);
        gritLpL_.set(11000.0f, 0.7f, fs); gritLpR_.set(11000.0f, 0.7f, fs);
        auto genv = [](float g) { float e = 0.2f + 2.0f * g * g; return e > 2.4f ? 2.4f : e; };
        float a0 = genv(0.5f * (gL0 + gR0)), a1 = genv(0.5f * (gL1 + gR1));
        float norm = SP(GritGain) * kGritNorm / std::sqrt(p > 1e-4f ? p : 1e-4f) * 0.25f;
        float st = (a1 - a0) * inv;
        for (int i = 0; i < n; ++i) {
            float e = (a0 + st * (float)(i + 1)) * norm;
            float xl = 0.0f, xr = 0.0f;
            if (r.uni() < p) { float u = r.uni(); xl = (r.u32() & 1 ? 1.0f : -1.0f) * (0.2f + 0.8f * u * u); }
            if (r.uni() < p) { float u = r.uni(); xr = (r.u32() & 1 ? 1.0f : -1.0f) * (0.2f + 0.8f * u * u); }
            HL[i] += gritLpL_.lp(gritHpL_.hp(xl)) * e;
            HR[i] += gritLpR_.lp(gritHpR_.hp(xr)) * e;
        }
    }
    if (sandEq > 0.0f) {
        const float c = (kSandEqCut - 1.0f) * sandEq;
        sandEqL_.set(kSandEqHz, kSandEqQ, fs); sandEqR_.set(kSandEqHz, kSandEqQ, fs);
        for (int i = 0; i < n; ++i) {
            L[i] += sandL[i] + c * sandEqL_.bpn(sandL[i]);
            R[i] += sandR[i] + c * sandEqR_.bpn(sandR[i]);
        }
    }

    // ---- surf ----
    if (SP(SurfGain) > 0.0f) {
        float w1[2];
        for (int c = 0; c < 2; ++c) {
            surfPh_[c] += dt * surfRate_[c];
            if (surfPh_[c] >= 1.0f) {
                surfPh_[c] -= 1.0f;
                surfRate_[c] = 1.0f / (6.0f + 5.0f * r.uni());
            }
            float ph = surfPh_[c];
            float shape = ph < 0.3f ? smoothstep(ph / 0.3f) : std::exp(-(ph - 0.3f) * 4.5f);
            w1[c] = 0.18f + 0.82f * shape;
        }
        surfLpL_.set(250.0f + 2200.0f * w1[0] * w1[0], 0.6f, fs);
        surfLpR_.set(250.0f + 2200.0f * w1[1] * w1[1], 0.6f, fs);
        float g = SP(SurfGain) * kSurfNorm;
        float a0 = surfPrev_[0], b0 = surfPrev_[1];
        float a1 = std::pow(w1[0], 1.3f), b1 = std::pow(w1[1], 1.3f);
        surfPrev_[0] = a1; surfPrev_[1] = b1;
        float sa = (a1 - a0) * inv, sb = (b1 - b0) * inv;
        for (int i = 0; i < n; ++i) {
            float wl = 0.8f * surfBL_.tick(r.bi()) + 0.35f * r.bi();
            float wr = 0.8f * surfBR_.tick(r.bi()) + 0.35f * r.bi();
            L[i] += surfLpL_.lp(wl) * g * (a0 + sa * (float)(i + 1));
            R[i] += surfLpR_.lp(wr) * g * (b0 + sb * (float)(i + 1));
        }
    }

    // ---- thunder ----
    thunderCooldown_ -= dt;
    if (SP(ThunderRate) > 0.0f && SP(ThunderGain) > 0.0f && thunderCooldown_ <= 0.0f &&
        thunderAuto_.load(std::memory_order_relaxed) && r.uni() < SP(ThunderRate) / 60.0f * dt)
        startThunder(SP(ThunderNear) + SP(ThunderSpread) * r.uni());
    for (int v = 0; v < kThunderVoices; ++v) {
        ThunderVoice& T = thunder_[v];
        if (!T.active) continue;
        T.fc = T.fcEnd + (T.fc - T.fcEnd) * std::exp(-dt / T.fcCoef);
        T.lpL.set(T.fc, 0.8f, fs); T.lpR.set(T.fc, 0.8f, fs);
        const float invRel = 1.0f / (float)(T.rel > 0 ? T.rel : 1);
        for (int i = 0; i < n; ++i) {
            float e = 0.0f;
            for (int k = 0; k < T.nb; ++k) {
                if ((float)T.t < T.on[k]) continue;
                T.atk[k] += (1.0f - T.atk[k]) * T.atkC[k];
                T.dec[k] *= T.decM[k];
                e += T.amp[k] * T.atk[k] * T.dec[k];
            }
            int32_t left = T.len - T.t;
            if (left < T.rel) e *= (float)left * invRel;
            float c = r.bi();
            float bl = T.bl.tick(0.6f * c + 0.8f * r.bi());
            float br = T.br.tick(0.6f * c + 0.8f * r.bi());
            float bc = T.bc.tick(r.bi());
            float sl = T.lpL.lp(bl) + 0.9f * T.subL.lp(bc);
            float sr = T.lpR.lp(br) + 0.9f * T.subR.lp(bc);
            float cd = 0.0f, cs = 0.0f;
            if (T.crack > 0.0f) {
                if (T.t < T.crackLen) {
                    float ed = 0.0f, es = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        if ((float)T.t < T.cOn[k]) continue;
                        T.cAtk[k] += (1.0f - T.cAtk[k]) * T.cAtkC[k];
                        T.cDec[k] *= T.cDecM[k];
                        (k < 2 ? ed : es) += T.cAmp[k] * T.cAtk[k] * T.cDec[k];
                    }
                    float fade = T.crackLen - T.t < 480 ? (float)(T.crackLen - T.t) * (1.0f / 480.0f) : 1.0f;
                    cd = T.crHp.hp(T.crLp.lp(r.bi())) * ed * T.crack * fade;
                    cs = T.slapLp.lp(r.bi()) * es * T.crack * fade;
                } else {
                    T.crack = 0.0f;
                }
            }
            L[i] += (sl * e + cd) * T.gain * T.panL + cs * T.gain * T.panR;
            R[i] += (sr * e + cd) * T.gain * T.panR + cs * T.gain * T.panL;
            if (++T.t >= T.len) { T.active = false; break; }
        }
    }

    // ---- output: DC block, occlusion LP, gain/duck smoothing, width, peak limiter, soft clip ----
    {
        float mt = muffleTarget_.load(std::memory_order_relaxed);
        float mC = 1.0f - std::exp(-dt / muffleTau_.load(std::memory_order_relaxed));
        muffle_ += (mt - muffle_) * mC;
        if (std::fabs(mt - muffle_) < 1e-4f) muffle_ = mt;
        float fc = kMuffleMaxHz * std::pow(kMuffleMinHz / kMuffleMaxHz, muffle_);
        mufL_.set(fc, 0.6f, fs); mufR_.set(fc, 0.6f, fs);
    }
    const float mufGain = 1.0f - 0.6f * muffle_;
    // Local rain on the shelter stays distinct from the low-passed outdoor ambience.
    // Impact energy identifies rain; snow/sand have no rain impacts. Follows the morphed gains.
    const float rain = clampf((SP(DropRate) * SP(DropGain) + SP(LeafRate) * SP(LeafGain) + SP(WoodRate) * SP(WoodGain) +
                               SP(WaterRate) * SP(WaterGain) + SP(MetalRate) * SP(MetalGain)) / 120.f, 0.f, 1.f);
    float localL[kChunk] = {}, localR[kChunk] = {};
    if (rain > 0.f && muffle_ > 0.f) {
        int taps = poisson(coverRng_, (45.f + 130.f * rain) * dt);
        for (int j = 0; j < taps; ++j)
            roof_.spawn(coverRng_, fs, n, 0.18f * rain, 450.f, 1800.f, 0.002f, 0.f, 0.0005f, 1.f);
        int drips = poisson(coverRng_, (1.f + 4.f * rain) * dt);
        for (int j = 0; j < drips; ++j)
            eaves_.spawn(coverRng_, fs, n, 0.32f * rain, 1000.f, 3300.f, 0.0016f, 0.f, 0.0006f, 1.f);
    }
    roof_.process(localL, localR, n, coverRng_);
    eaves_.process(localL, localR, n, coverRng_);
    const float Rdc = 1.0f - 2.0f * kPi * 15.0f / fs;
    const float relC = 1.0f - std::exp(-1.0f / (0.25f * fs));
    const bool widthOn = width_ != 1.0f || wTarget != 1.0f;
    for (int i = 0; i < n; ++i) {
        gain_ += (gTarget - gain_) * gC;
        duck_ += (dTarget - duck_) * dC;
        if (dTarget == 1.f && duck_ > 0.9999f) duck_ = 1.f;   // float smoothing can stall just short of mute
        float g = (float)(gain_ * (1.0f - duck_) * mufGain);
        float yl = L[i] - dcxL_ + Rdc * dcyL_; dcxL_ = L[i]; dcyL_ = yl;
        float yr = R[i] - dcxR_ + Rdc * dcyR_; dcxR_ = R[i]; dcyR_ = yr;
        shelterDetail_ += (detailTarget - shelterDetail_) * detailC;
        if (std::fabs(detailTarget - shelterDetail_) < 1e-6) shelterDetail_ = detailTarget;
        const float localGain = (float)(gain_ * (1.0f - duck_) * muffle_ * (float)shelterDetail_);
        float ol = mufL_.lp(yl) * g + localL[i] * localGain;
        float orr = mufR_.lp(yr) * g + localR[i] * localGain;
        if (widthOn) {
            width_ += (wTarget - width_) * gC;
            if (std::fabs(wTarget - width_) < 1e-5f) width_ = wTarget;
            const float mid = 0.5f * (ol + orr), side = 0.5f * (ol - orr) * width_;
            ol = mid + side; orr = mid - side;
        }
        float pk = std::fabs(ol) > std::fabs(orr) ? std::fabs(ol) : std::fabs(orr);
        if (pk * lim_ > kLimThresh) lim_ = kLimThresh / pk;
        else lim_ += (1.0f - lim_) * relC;
        ol *= lim_; orr *= lim_;
        float al = std::fabs(ol), ar = std::fabs(orr);   // safety net only (limiter keeps |x| <= 0.5)
        if (al > 0.7f) ol = std::copysign(0.7f + 0.27f * std::tanh((al - 0.7f) / 0.27f), ol);
        if (ar > 0.7f) orr = std::copysign(0.7f + 0.27f * std::tanh((ar - 0.7f) / 0.27f), orr);
        out[2 * i] = ol;
        out[2 * i + 1] = orr;
    }
#undef SP
}

}  // namespace storm

// ------------------------------------------------------------------ C API (see stormsynth_c.h)
// Compiled in when stormsynth_c.h sits next to this header (or STORMSYNTH_NO_C_API is defined to skip it).
#if !defined(STORMSYNTH_NO_C_API) && defined(__has_include)
#if __has_include("stormsynth_c.h")
#include "stormsynth_c.h"
#define STORMSYNTH_HAS_C_API 1
#endif
#endif
#ifdef STORMSYNTH_HAS_C_API
extern "C" {
struct storm_synth { storm::Synth s; storm_synth(float fs, uint32_t seed) : s(fs, seed) {} };

storm_synth* storm_create(float sampleRate, uint32_t seed) { return new (std::nothrow) storm_synth(sampleRate, seed); }
void storm_destroy(storm_synth* h) { delete h; }
int storm_version(void) { return STORMSYNTH_VERSION_MAJOR * 10000 + STORMSYNTH_VERSION_MINOR * 100 + STORMSYNTH_VERSION_PATCH; }

void storm_set_preset(storm_synth* h, int preset, float intensity, float fadeSeconds) {
    if (h && preset >= 0 && preset < storm::kNumPresets) h->s.setPreset((storm::Preset)preset, intensity, fadeSeconds);
}
void storm_set_default_fade(storm_synth* h, float s) { if (h) h->s.setDefaultFade(s); }
void storm_set_macro(storm_synth* h, int m, float v) { if (h) h->s.setMacro((storm::Macro)m, v); }
float storm_get_macro(const storm_synth* h, int m) { return (h && m >= 0 && m < storm::kNumMacros) ? h->s.macro((storm::Macro)m) : 0.0f; }
float storm_get_macro_target(const storm_synth* h, int m) { return (h && m >= 0 && m < storm::kNumMacros) ? h->s.macroTarget((storm::Macro)m) : 0.0f; }
void storm_set_param(storm_synth* h, int p, float v, float glide) { if (h) h->s.setParam((storm::Param)p, v, glide); }
float storm_get_param(const storm_synth* h, int p) { return h ? h->s.getParam((storm::Param)p) : 0.0f; }
float storm_get_param_target(const storm_synth* h, int p) { return h ? h->s.paramTarget((storm::Param)p) : 0.0f; }
void storm_set_muffle(storm_synth* h, float a, float s) { if (h) h->s.setMuffle(a, s); }
void storm_set_duck(storm_synth* h, float a, float s) { if (h) h->s.setDuck(a, s); }
void storm_set_master_gain(storm_synth* h, float g) { if (h) h->s.setMasterGain(g); }
void storm_set_shelter_detail(storm_synth* h, float g) { if (h) h->s.setShelterDetail(g); }
void storm_set_stereo_width(storm_synth* h, float w) { if (h) h->s.setStereoWidth(w); }
void storm_discard_transient_events(storm_synth* h) { if (h) h->s.discardTransientEvents(); }
void storm_trigger_thunder(storm_synth* h, float d, float pan) { if (h) h->s.triggerThunder(d, pan); }
void storm_set_thunder_auto(storm_synth* h, int on) { if (h) h->s.setThunderAuto(on != 0); }
void storm_render(storm_synth* h, float* out, uint32_t frames) {
    if (h) h->s.render(out, frames);
    else if (out) std::memset(out, 0, sizeof(float) * 2 * frames);
}
int storm_idle(const storm_synth* h) { return h ? (int)h->s.idle() : 1; }
void storm_set_sample_rate(storm_synth* h, float fs) { if (h) h->s.setSampleRate(fs); }
void storm_reset(storm_synth* h) { if (h) h->s.reset(); }

size_t storm_serialize(const storm_synth* h, char* buf, size_t cap) {
    if (!h) return 0;
    std::string s = h->s.serialize();
    if (buf && cap) {
        size_t n = s.size() < cap - 1 ? s.size() : cap - 1;
        std::memcpy(buf, s.data(), n);
        buf[n] = 0;
    }
    return s.size();
}
int storm_deserialize(storm_synth* h, const char* text, float glide) { return h ? (int)h->s.deserialize(text, glide) : 0; }

int storm_preset_count(void) { return storm::kNumPresets; }
const char* storm_preset_name(int i) { return storm::presetName((storm::Preset)i); }
const char* storm_preset_description(int i) { return storm::presetDescription((storm::Preset)i); }
int storm_preset_from_name(const char* name) { storm::Preset p; return storm::presetFromName(name, &p) ? (int)p : -1; }

int storm_param_count(void) { return storm::kNumParams; }
int storm_param_info(int i, storm_param_info_t* out) {
    if (!out || i < 0 || i >= storm::kNumParams) return 0;
    const storm::ParamInfo& p = storm::paramInfo(i);
    out->name = p.name; out->group = p.group; out->unit = p.unit; out->description = p.description;
    out->min = p.min; out->max = p.max; out->def = p.def; out->curve = (int)p.curve;
    return 1;
}
int storm_macro_count(void) { return storm::kNumMacros; }
int storm_macro_info(int i, storm_macro_info_t* out) {
    if (!out || i < 0 || i >= storm::kNumMacros) return 0;
    const storm::MacroInfo& m = storm::macroInfo(i);
    out->name = m.name; out->label = m.label; out->group = m.group; out->unit = m.unit;
    out->min = m.min; out->max = m.max; out->def = m.def;
    return 1;
}
}  // extern "C"
#endif  // STORMSYNTH_HAS_C_API

#endif  // STORMSYNTH_IMPLEMENTATION

/*
MIT License

Copyright (c) 2026 NieRWeather contributors
Copyright (c) 2026 stormsynth contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of
the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
IN THE SOFTWARE.
*/
