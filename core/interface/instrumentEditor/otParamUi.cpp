#ifndef PLATFORM_IMX

#include "instrumentEditor/otParamUi.h"

#include "audio/engines/wtfm.h"
#include "audio/synth_params.h"
#include "formats/patch_pb.h"

#include <cmath>
#include <cstdio>

namespace {

enum Fmt : uint8_t
{
    kPct,
    kVal100,
    kSec,
    kHz,
    kLfo,
    kEnum,
    kOnOff,
    kCents,
    kRatio,
    kPctMax
};

struct PUi
{
    const char* label;
    uint8_t fmt;
    const char* const* names;
    uint8_t nameCount;
};

struct Sec
{
    const char* name;
    const uint8_t* params;
    uint8_t count;
    int8_t macro;
};

const char* const kSubMode[6] = {"-1 Oct Square", "-1 Oct Pulse", "-1 Oct Triangle",
                                 "-2 Oct Square", "-2 Oct Pulse", "-2 Oct Triangle"};
const char* const kAcdFilter[3] = {"LP SVF 12dB", "LP SVF 24dB", "LP RD3"};
const char* const kFilter15[15] = {"LP MG 24dB", "LP OB 24dB", "LP OB 12dB", "LP SVF 24dB", "LP SVF 12dB",
                                   "HP OB 24dB", "HP OB 12dB", "HP SVF 24dB", "HP SVF 12dB", "BP OB 24dB",
                                   "BP OB 12dB", "BP SVF 24dB", "BP SVF 12dB", "Notch SVF 24dB", "Notch SVF 12dB"};
const char* const kWave[6] = {"Triangle", "Sine", "Ramp Up", "Ramp Down", "Square", "Random S&H"};
const char* const kRetrig[3] = {"Free Running", "One Shot", "Note"};
const char* const kGlide[4] = {"Always", "Overlap", "Legato", "Legato Overlap"};
const char* const kModSrc[5] = {"Amp Env", "Env 1 (Fltr)", "Env 2", "LFO 1", "LFO 2"};
const char* const kWtfmDest[14] = {"Osc1 Pitch", "Osc2 Pitch", "Op1 Shape", "Op2 Shape", "Op1 Feedback",
                                  "Op2 Feedback", "Op21 Feedback", "FM", "Filter Cutoff", "Amp Env Sustain",
                                  "Flt Env Sustain", "Wave Env Sustain", "Volume", "Flt Env Decay"};
const char* const kCharacter[9] = {"Smoother", "Sharper", "Wilder", "Add 1", "Add 2",
                                  "Add 3", "Add 5", "Add 7", "Add 11"};

#define E(n) kEnum, n, uint8_t(sizeof(n) / sizeof((n)[0]))
#define F(f) f, nullptr, 0

#if !defined(OT_NO_ACD)
const PUi kAcd[30] = {
    {"Saw Mix", F(kPct)},       {"Square Mix", F(kPct)},   {"Sub Mix", F(kPct)},
    {"Noise Mix", F(kPct)},     {"PW", F(kPct)},           {"Sub Mode", E(kSubMode)},
    {"PW LFO", F(kPct)},        {"PW Env", F(kPct)},       {"Pitch LFO", F(kPctMax)},
    {"Cutoff", F(kHz)},         {"Resonance", F(kPctMax)}, {"Type", E(kAcdFilter)},
    {"Note Track", F(kPct)},    {"LFO Amt", F(kPct)},      {"Env Amt", F(kPct)},
    {"Attack", F(kSec)},        {"Decay", F(kSec)},        {"Sustain", F(kPct)},
    {"Release", F(kSec)},       {"Attack", F(kSec)},       {"Decay", F(kSec)},
    {"Sustain", F(kPct)},       {"Release", F(kSec)},      {"Frequency", F(kLfo)},
    {"Waveform", E(kWave)},     {"Retrigger", E(kRetrig)}, {"Glide Mode", E(kGlide)},
    {"Glide Time", F(kSec)},    {"Volume", F(kPct)},       {"Width", F(kPct)},
};
const uint8_t kAcdOsc[] = {0, 1, 2, 3, 4, 5, 8, 7, 6};
const uint8_t kAcdFlt[] = {9, 10, 11, 14, 12, 13};
const uint8_t kAcdAmp[] = {15, 16, 17, 18};
const uint8_t kAcdEnv[] = {19, 20, 21, 22};
const uint8_t kAcdLfo[] = {23, 24, 25};
const uint8_t kAcdVoice[] = {26, 27, 28, 29};
#endif

#define MODROW(k) {"Src " #k, E(kModSrc)}, {"Dest " #k, E(kWtfmDest)}, {"Amt " #k, F(kPctMax)}
const PUi kWtfm[64] = {
    {"Ratio 1", F(kRatio)},    {"Ratio 2", F(kRatio)},    {"Finetune 1", F(kCents)},
    {"Finetune 2", F(kCents)}, {"Shape 1", F(kVal100)},   {"Shape 2", F(kVal100)},
    {nullptr, F(kVal100)},     {nullptr, F(kVal100)},     {"Oversampling", F(kOnOff)},
    {"Character 1", E(kCharacter)}, {"Character 2", E(kCharacter)}, {"FM", F(kPct)},
    {"Feedback 1", F(kPct)},   {"Feedback 2", F(kPct)},   {"Feedback 2>1", F(kPct)},
    {"Type", E(kFilter15)},    {"Cutoff", F(kHz)},        {"Resonance", F(kPctMax)},
    {"Env Amt", F(kPct)},      {"Note Track", F(kPct)},   {"Attack", F(kSec)},
    {"Decay", F(kSec)},        {"Sustain", F(kPct)},      {"Release", F(kSec)},
    {"Attack", F(kSec)},       {"Decay", F(kSec)},        {"Sustain", F(kPct)},
    {"Release", F(kSec)},      {"Attack", F(kSec)},       {"Decay", F(kSec)},
    {"Sustain", F(kPct)},      {"Release", F(kSec)},      {"Ratio", F(kLfo)},
    {"Waveform", E(kWave)},    {"Retrigger", E(kRetrig)}, {"Sync", F(kOnOff)},
    {"Ratio", F(kLfo)},        {"Waveform", E(kWave)},    {"Retrigger", E(kRetrig)},
    {"Sync", F(kOnOff)},       {"Glide Mode", E(kGlide)}, {"Glide Time", F(kSec)},
    {"Volume", F(kPct)},
    MODROW(1), MODROW(2), MODROW(3), MODROW(4), MODROW(5), MODROW(6),
    {"Reset 1", F(kOnOff)},    {"Reset 2", F(kOnOff)},    {"Width", F(kPct)},
};
#undef MODROW
const uint8_t kWtfmOsc[] = {11, 0, 1, 4, 5, 9, 10, 12, 13, 14, 2, 3, 61, 62, 8};
const uint8_t kWtfmFlt[] = {16, 17, 15, 18, 19};
const uint8_t kWtfmAmp[] = {20, 21, 22, 23};
const uint8_t kWtfmEnv1[] = {24, 25, 26, 27};
const uint8_t kWtfmEnv2[] = {28, 29, 30, 31};
const uint8_t kWtfmLfo1[] = {32, 33, 34, 35};
const uint8_t kWtfmLfo2[] = {36, 37, 38, 39};
const uint8_t kWtfmMod[] = {43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60};
const uint8_t kWtfmVoice[] = {40, 41, 42, 63};

#define S(name, arr) {name, arr, uint8_t(sizeof(arr)), -1}
#define M(name, idx) {name, nullptr, 0, idx}
#if !defined(OT_NO_ACD)
const Sec kAcdSec[] = {S("Osc", kAcdOsc),     S("Filter", kAcdFlt), S("Amp Env", kAcdAmp),
                       S("Env 1", kAcdEnv),   S("LFO 1", kAcdLfo),  S("Voice", kAcdVoice),
                       M("M1", 0), M("M2", 1), M("M3", 2), M("M4", 3), M("M5", 4), M("M6", 5), M("M7", 6)};
#endif
const Sec kWtfmSec[] = {S("Osc", kWtfmOsc),     S("Filter", kWtfmFlt), S("Amp Env", kWtfmAmp),
                        S("Env 1", kWtfmEnv1),  S("Env 2", kWtfmEnv2), S("LFO 1", kWtfmLfo1),
                        S("LFO 2", kWtfmLfo2),  S("Mod", kWtfmMod),    S("Voice", kWtfmVoice),
                        M("M1", 0), M("M2", 1), M("M3", 2), M("M4", 3), M("M5", 4), M("M6", 5), M("M7", 6)};
#undef S
#undef M
#undef E
#undef F

const PUi* table(int engine, int* count)
{
    if (engine == ot::kSynthEngineWtfm)
    {
        *count = 64;
        return kWtfm;
    }
#if !defined(OT_NO_ACD)
    if (engine == ot::kSynthEngineAcd)
    {
        *count = 30;
        return kAcd;
    }
#endif
    *count = 0;
    return nullptr;
}

const Sec* sections(int engine, int* count)
{
    if (engine == ot::kSynthEngineWtfm)
    {
        *count = int(sizeof(kWtfmSec) / sizeof(kWtfmSec[0]));
        return kWtfmSec;
    }
#if !defined(OT_NO_ACD)
    if (engine == ot::kSynthEngineAcd)
    {
        *count = int(sizeof(kAcdSec) / sizeof(kAcdSec[0]));
        return kAcdSec;
    }
#endif
    *count = 0;
    return nullptr;
}

const PUi* uiAt(int engine, int index)
{
    int n = 0;
    const PUi* t = table(engine, &n);
    if (!t || index < 0 || index >= n || !t[index].label)
        return nullptr;
    return &t[index];
}

int roundi(float v)
{
    return int(std::lround(v));
}

float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float pctScale(int engine, int index)
{
    const ot::PatchParamRange* r = ot::audio::synthParamRange(engine, index);
    const float m = r ? (std::fabs(r->max) > std::fabs(r->min) ? std::fabs(r->max) : std::fabs(r->min)) : 1.0f;
    return m > 0.0f ? m : 1.0f;
}

} // namespace

int otSectionCount(int engineId)
{
    int n = 0;
    sections(engineId, &n);
    return n;
}

const char* otSectionName(int engineId, int section)
{
    int n = 0;
    const Sec* s = sections(engineId, &n);
    if (!s || section < 0 || section >= n)
        return "";
    return s[section].name;
}

int otSectionMacro(int engineId, int section)
{
    int n = 0;
    const Sec* s = sections(engineId, &n);
    if (!s || section < 0 || section >= n)
        return -1;
    return s[section].macro;
}

int otSectionParamCount(int engineId, int section)
{
    int n = 0;
    const Sec* s = sections(engineId, &n);
    if (!s || section < 0 || section >= n || s[section].macro >= 0)
        return 0;
    return s[section].count;
}

int otSectionParamIndex(int engineId, int section, int row)
{
    int n = 0;
    const Sec* s = sections(engineId, &n);
    if (!s || section < 0 || section >= n || row < 0 || row >= s[section].count)
        return -1;
    return s[section].params[row];
}

const char* otParamLabel(int engineId, int index)
{
    const PUi* u = uiAt(engineId, index);
    return u ? u->label : "";
}

void otFormatParam(int engineId, int index, float value, char* out, int cap)
{
    const PUi* u = uiAt(engineId, index);
    if (!u)
    {
        std::snprintf(out, size_t(cap), "%.2f", double(value));
        return;
    }
    switch (u->fmt)
    {
        case kPct: std::snprintf(out, size_t(cap), "%d %%", roundi(value * 100.0f)); break;
        case kVal100: std::snprintf(out, size_t(cap), "%d", roundi(value * 100.0f)); break;
        case kSec: std::snprintf(out, size_t(cap), "%.2f s", double(value)); break;
        case kHz:
            if (value >= 1000.0f)
                std::snprintf(out, size_t(cap), "%.2f kHz", double(value) / 1000.0);
            else
                std::snprintf(out, size_t(cap), "%d Hz", roundi(value));
            break;
        case kLfo: std::snprintf(out, size_t(cap), "%.2f Hz", double(value)); break;
        case kEnum:
        {
            const int i = roundi(value);
            if (u->names && i >= 0 && i < u->nameCount)
                std::snprintf(out, size_t(cap), "%s", u->names[i]);
            else
                std::snprintf(out, size_t(cap), "%d", i);
            break;
        }
        case kOnOff: std::snprintf(out, size_t(cap), "%s", value >= 0.5f ? "On" : "Off"); break;
        case kCents: std::snprintf(out, size_t(cap), "%d c", roundi(value)); break;
        case kRatio:
            std::snprintf(out, size_t(cap), "%.2f", double(ot::audio::wtfm::ratioOf(roundi(value))));
            break;
        case kPctMax:
            std::snprintf(out, size_t(cap), "%d %%", roundi(value / pctScale(engineId, index) * 100.0f));
            break;
        default: std::snprintf(out, size_t(cap), "%.2f", double(value)); break;
    }
}

float otStepParam(int engineId, int index, float value, int delta)
{
    const ot::PatchParamRange* r = ot::audio::synthParamRange(engineId, index);
    const PUi* u = uiAt(engineId, index);
    if (!r || !u || delta == 0)
        return value;
    const float lo = r->min;
    const float hi = r->max;
    float next = value;
    switch (u->fmt)
    {
        case kEnum:
        case kOnOff:
        case kCents:
        case kRatio: next = std::floor(value + 0.5f) + float(delta); break;
        case kPctMax:
        {
            const float st = pctScale(engineId, index) / 100.0f;
            next = std::round(value / st + float(delta)) * st;
            break;
        }
        case kHz:
        case kLfo:
        {
            const float floorHz = lo > 0.1f ? lo : 0.1f;
            const float base = value < floorHz ? floorHz : value;
            next = base * std::exp2(float(delta) / 24.0f);
            if (delta < 0 && next <= floorHz)
                next = lo;
            break;
        }
        case kSec:
        {
            const int dir = delta > 0 ? 1 : -1;
            const int steps = delta > 0 ? delta : -delta;
            for (int i = 0; i < steps; i++)
            {
                const float a = dir > 0 ? next : next - 1e-4f;
                const float st = a < 1.0f ? 0.01f : (a < 3.0f ? 0.05f : 0.1f);
                next += float(dir) * st;
            }
            next = std::round(next * 100.0f) / 100.0f;
            break;
        }
        default:
        {
            const float span = hi - lo;
            const float st = span / (span > 2.5f ? 200.0f : 100.0f);
            next = std::round((value + st * float(delta)) * 100.0f) / 100.0f;
            break;
        }
    }
    if (r->flags & ot::kParamFlagNoRange)
        return next;
    return clampf(next, lo, hi);
}

#endif
