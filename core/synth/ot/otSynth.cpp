#ifndef PLATFORM_IMX

#include "otSynth.h"

#include "audio/engines/acd.h"
#include "audio/engines/wtfm.h"
#include "audio/synth_params.h"
#include "formats/patch_pb.h"
#include "interruptsControl.h"
#include "mtSequencer.h"
#include "TrackerImpl.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr int kSlots = 3;
constexpr int kVoices = 4;
constexpr float kMixTrim = 0.8f;

struct Slot {
    ot::SynthPatch patch;
    ot::audio::SynthSlotScratch scratch;
    ot::audio::ISynthEngine* engine = nullptr;
    uint8_t macro[ot::audio::kSynthSeqMacros] = {};
    uint32_t serial = 1;
};

struct Voice {
    ot::audio::SynthVoice eng;
    float velocity = 1.0f;
    uint32_t age = 0;
    bool alive = false;
};

Slot gSlot[kSlots];
Voice gVoice[kVoices];
uint32_t gAge = 1;
uint8_t gPatchFile[ot::kPatchMaxFileSize];
char gLabel[kSlots][12];
float gBusL[kBlock];
float gBusR[kBlock];
float gVoiceL[kBlock];
float gVoiceR[kBlock];

const char* kSideName[kSlots] = {"project.os1", "project.os2", "project.os3"};
const char* kFallback[kSlots] = {
    "Patches/WTFM/S1.patch",
    "Patches/ACD/S2.patch",
    "Patches/WTFM/S3.patch",
};
const int32_t kDefaultEngine[kSlots] = {
    ot::kSynthEngineWtfm, ot::kSynthEngineAcd, ot::kSynthEngineWtfm};

ot::audio::ISynthEngine* engineFor(int32_t id)
{
    if (id == ot::kSynthEngineWtfm)
        return ot::audio::wtfm::engine();
    if (id == ot::kSynthEngineAcd)
        return ot::audio::synthAcdEngine();
    return nullptr;
}

void refreshLabel(int slot)
{
    const char* name = ot::patchEngineName(gSlot[slot].patch.engine);
    if (!name)
        name = "----";
    std::snprintf(gLabel[slot], sizeof(gLabel[slot]), "S%d %s", slot + 1, name);
}

void bindSlot(int slot)
{
    Slot& s = gSlot[slot];
    s.engine = engineFor(s.patch.engine);
    if (s.engine)
        s.engine->slotReset(s.scratch);
    for (int k = 0; k < ot::audio::kSynthSeqMacros; k++)
        s.macro[k] = ot::audio::synthMacroDefault(s.patch.macros[k].bipolar);
    s.serial++;
    refreshLabel(slot);
}

void initSlot(int slot)
{
    std::memset(&gSlot[slot].patch, 0, sizeof(gSlot[slot].patch));
    ot::patchInit(kDefaultEngine[slot], &gSlot[slot].patch);
    bindSlot(slot);
}

int slotPoly(int slot)
{
    const ot::SynthPatch& p = gSlot[slot].patch;
    if (p.polyPresent && p.poly >= 1 && p.poly <= kVoices)
        return p.poly;
    const int32_t stored = mtProject.values.synthPart[slot].voiceCount;
    if (stored >= 1 && stored <= kVoices)
        return int(stored);
    return kVoices;
}

float slotGain(int slot)
{
    const float db = mtProject.values.synthPart[slot].gainDb;
    if (!std::isfinite(db))
        return kMixTrim;
    const float linear = std::pow(10.0f, db * (1.0f / 20.0f));
    if (!std::isfinite(linear) || linear < 0.0f)
        return kMixTrim;
    return linear * kMixTrim;
}

void slotPan(int slot, float& left, float& right)
{
    float pan = mtProject.values.synthPart[slot].panning;
    if (!std::isfinite(pan))
        pan = 0.0f;
    if (pan < -1.0f)
        pan = -1.0f;
    if (pan > 1.0f)
        pan = 1.0f;
    left = pan <= 0.0f ? 1.0f : 1.0f - pan;
    right = pan >= 0.0f ? 1.0f : 1.0f + pan;
}

bool sidePath(char* out, size_t cap, const char* projectFilePath, int slot)
{
    if (!projectFilePath || !out || slot < 0 || slot >= kSlots)
        return false;
    const size_t len = std::strlen(projectFilePath);
    const char* tail = "project.mt";
    const size_t tailLen = 10;
    if (len < tailLen || std::strcmp(projectFilePath + len - tailLen, tail) != 0)
        return false;
    const char* name = kSideName[slot];
    const size_t nameLen = std::strlen(name);
    if (len - tailLen + nameLen + 1 > cap)
        return false;
    std::memcpy(out, projectFilePath, len - tailLen);
    std::memcpy(out + len - tailLen, name, nameLen + 1);
    return true;
}

FileSystem* fileSystem()
{
    TrackerImpl* tracker = TrackerImpl::getInstance();
    if (!tracker || !tracker->getPlatform())
        return nullptr;
    return tracker->getPlatform()->getFileSystem();
}

bool readWholeFile(const char* path, uint8_t* dst, size_t cap, size_t* outLen)
{
    FileSystem* fs = fileSystem();
    if (!fs || !path || !fs->exists(path))
        return false;
    const size_t n = fs->getFileSize(path);
    if (n == 0 || n > cap)
        return false;
    auto [opened, handle] = fs->openFile(path, FileSystem::kRead);
    if (!opened || !handle)
        return false;
    const int32_t got = fs->readFile(dst, n, handle);
    fs->closeFile(handle, true);
    if (got < 0 || size_t(got) != n)
        return false;
    *outLen = n;
    return true;
}

bool writeWholeFile(const char* path, const uint8_t* src, size_t n)
{
    FileSystem* fs = fileSystem();
    if (!fs || !path)
        return false;
    if (fs->exists(path))
        fs->remove(path);
    auto [opened, handle] = fs->openFile(path, FileSystem::kWriteCreateNew);
    if (!opened || !handle)
        return false;
    const int32_t wrote = fs->writeFile(src, n, handle);
    fs->closeFile(handle, true);
    return wrote >= 0 && size_t(wrote) == n;
}

bool loadPatchBytes(int slot, const uint8_t* data, size_t len)
{
    ot::SynthPatch decoded;
    std::memset(&decoded, 0, sizeof(decoded));
    if (ot::decodePatch(data, len, &decoded) != ot::PatchStatus::kOk)
        return false;
    if (!engineFor(decoded.engine))
        return false;
    gSlot[slot].patch = decoded;
    bindSlot(slot);
    return true;
}

bool loadPatchPath(int slot, const char* path)
{
    size_t len = 0;
    if (!readWholeFile(path, gPatchFile, sizeof(gPatchFile), &len))
        return false;
    return loadPatchBytes(slot, gPatchFile, len);
}

void silenceVoice(Voice& voice)
{
    voice.alive = false;
    voice.eng.gate = false;
    voice.eng.level = 0.0f;
}

void fillParams(int slot, float velocity, ot::audio::SynthParams& params)
{
    const Slot& s = gSlot[slot];
    params = {};
    params.engine = s.patch.engine;
    params.count = ot::audio::synthEffectiveParams(s.patch, s.macro, velocity, params.end);
    for (int i = 0; i < params.count; i++)
        params.start[i] = params.end[i];
    params.moving = false;
    params.serial = s.serial;
}

} // namespace

void otSynthReset()
{
    DISABLE_AUDIO_INTERRUPTS();
    for (int i = 0; i < kVoices; i++)
        silenceVoice(gVoice[i]);
    for (int i = 0; i < kSlots; i++)
        initSlot(i);
    ENABLE_AUDIO_INTERRUPTS();
}

void otSynthLoadBeside(const char* projectFilePath)
{
    otSynthReset();
    for (int slot = 0; slot < kSlots; slot++)
    {
        char path[255];
        bool loaded = false;
        if (sidePath(path, sizeof(path), projectFilePath, slot))
            loaded = loadPatchPath(slot, path);
        if (!loaded)
            loadPatchPath(slot, kFallback[slot]);
    }
}

bool otSynthSaveBeside(const char* projectFilePath)
{
    bool ok = true;
    for (int slot = 0; slot < kSlots; slot++)
    {
        char path[255];
        if (!sidePath(path, sizeof(path), projectFilePath, slot))
            return false;
        size_t written = 0;
        if (ot::encodePatch(gSlot[slot].patch, gPatchFile, sizeof(gPatchFile), &written) !=
            ot::PatchStatus::kOk)
        {
            ok = false;
            continue;
        }
        if (!writeWholeFile(path, gPatchFile, written))
            ok = false;
    }
    return ok;
}

void otSynthSetMacro(int slot, int macro, int value)
{
    if (slot < 0 || slot >= kSlots || macro < 0 || macro >= ot::audio::kSynthSeqMacros)
        return;
    if (value < 0)
        value = 0;
    if (value > 127)
        value = 127;
    DISABLE_AUDIO_INTERRUPTS();
    if (gSlot[slot].macro[macro] != uint8_t(value))
    {
        gSlot[slot].macro[macro] = uint8_t(value);
        gSlot[slot].serial++;
    }
    ENABLE_AUDIO_INTERRUPTS();
}

void otSynthNoteOff(int slot, int note)
{
    if (slot < 0 || slot >= kSlots)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    Slot& s = gSlot[slot];
    if (s.engine)
    {
        ot::audio::SynthParams params;
        fillParams(slot, 1.0f, params);
        for (int i = 0; i < kVoices; i++)
        {
            Voice& voice = gVoice[i];
            if (!voice.alive || !voice.eng.gate || voice.eng.slot != uint8_t(slot) ||
                voice.eng.note != uint8_t(note))
                continue;
            s.engine->noteOff(voice.eng, params);
            voice.eng.gate = false;
        }
    }
    ENABLE_AUDIO_INTERRUPTS();
}

void otSynthAllNotesOff()
{
    DISABLE_AUDIO_INTERRUPTS();
    for (int slot = 0; slot < kSlots; slot++)
    {
        Slot& s = gSlot[slot];
        if (!s.engine)
            continue;
        ot::audio::SynthParams params;
        fillParams(slot, 1.0f, params);
        for (int i = 0; i < kVoices; i++)
        {
            Voice& voice = gVoice[i];
            if (!voice.alive || voice.eng.slot != uint8_t(slot) || !voice.eng.gate)
                continue;
            s.engine->noteOff(voice.eng, params);
            voice.eng.gate = false;
        }
        for (int k = 0; k < ot::audio::kSynthSeqMacros; k++)
            s.macro[k] = ot::audio::synthMacroDefault(s.patch.macros[k].bipolar);
        s.serial++;
    }
    ENABLE_AUDIO_INTERRUPTS();
}

void otSynthNoteOn(int slot, int note, int velocityMidi)
{
    if (slot < 0 || slot >= kSlots || note < 0 || note > 127)
        return;
    if (velocityMidi < 0)
        velocityMidi = 0;
    if (velocityMidi > 127)
        velocityMidi = 127;

    DISABLE_AUDIO_INTERRUPTS();
    Slot& s = gSlot[slot];
    if (!s.engine)
    {
        ENABLE_AUDIO_INTERRUPTS();
        return;
    }

    const float velocity = float(velocityMidi) * (1.0f / 127.0f);
    const int poly = slotPoly(slot);
    Voice* same = nullptr;
    Voice* oldest = nullptr;
    int gated = 0;
    for (int i = 0; i < kVoices; i++)
    {
        Voice& voice = gVoice[i];
        if (!voice.alive || voice.eng.slot != uint8_t(slot) || !voice.eng.gate)
            continue;
        gated++;
        if (voice.eng.note == uint8_t(note))
            same = &voice;
        if (!oldest || voice.age < oldest->age)
            oldest = &voice;
    }

    bool reused = false;
    bool overlap = false;
    Voice* dest = same;
    if (dest)
    {
        reused = true;
        overlap = true;
    }
    else
    {
        if (gated >= poly && oldest)
        {
            ot::audio::SynthParams offParams;
            fillParams(slot, oldest->velocity, offParams);
            s.engine->noteOff(oldest->eng, offParams);
            oldest->eng.gate = false;
        }

        Voice* quietRelease = nullptr;
        for (int i = 0; i < kVoices; i++)
        {
            Voice& voice = gVoice[i];
            if (!voice.alive)
            {
                dest = &voice;
                break;
            }
            if (!voice.eng.gate &&
                (!quietRelease || voice.eng.level < quietRelease->eng.level))
                quietRelease = &voice;
        }
        if (!dest)
            dest = quietRelease;
        if (!dest)
        {
            dest = &gVoice[0];
            for (int i = 1; i < kVoices; i++)
            {
                if (gVoice[i].eng.level < dest->eng.level)
                    dest = &gVoice[i];
            }
            if (dest->alive && dest->eng.gate && dest->eng.slot < kSlots)
            {
                Slot& other = gSlot[dest->eng.slot];
                if (other.engine)
                {
                    ot::audio::SynthParams offParams;
                    fillParams(dest->eng.slot, dest->velocity, offParams);
                    other.engine->noteOff(dest->eng, offParams);
                }
            }
        }
    }

    if (!reused)
    {
        const uint8_t keptSlot = uint8_t(slot);
        std::memset(&dest->eng, 0, sizeof(dest->eng));
        dest->eng.slot = keptSlot;
    }
    dest->eng.slotScratch = &s.scratch;
    dest->eng.note = uint8_t(note);
    dest->eng.gate = true;
    dest->eng.fading = false;
    dest->eng.bend = 0.0f;
    dest->eng.bendStart = 0.0f;
    dest->eng.cutoffOct = 0.0f;
    dest->velocity = velocity;
    dest->age = gAge++;
    dest->alive = true;

    ot::audio::SynthParams params;
    fillParams(slot, velocity, params);
    ot::audio::SynthNote played;
    played.pitch = float(note);
    played.velocity = velocity;
    played.note = uint8_t(note);
    played.overlap = overlap;
    played.reused = reused;
    played.fxGlide = false;
    s.engine->noteOn(dest->eng, params, played);
    ENABLE_AUDIO_INTERRUPTS();
}

void otSynthRender(int16_t* left, int16_t* right)
{
    if (!left || !right)
        return;

    bool any = false;
    for (int i = 0; i < kVoices; i++)
    {
        if (gVoice[i].alive)
            any = true;
    }
    if (!any)
        return;

    const float tempo = sequencer.getCurrentTempo();
    for (int slot = 0; slot < kSlots; slot++)
    {
        Slot& s = gSlot[slot];
        if (!s.engine)
            continue;

        bool slotSounds = false;
        for (int i = 0; i < kVoices; i++)
        {
            if (gVoice[i].alive && gVoice[i].eng.slot == uint8_t(slot))
                slotSounds = true;
        }
        if (!slotSounds)
            continue;

        s.engine->setTempo(tempo);
        ot::audio::SynthParams prep;
        fillParams(slot, 1.0f, prep);
        s.engine->prepare(s.scratch, prep);

        std::memset(gBusL, 0, sizeof(gBusL));
        std::memset(gBusR, 0, sizeof(gBusR));
        for (int i = 0; i < kVoices; i++)
        {
            Voice& voice = gVoice[i];
            if (!voice.alive || voice.eng.slot != uint8_t(slot))
                continue;
            ot::audio::SynthParams params;
            fillParams(slot, voice.velocity, params);
            const int volIndex = ot::patchVolumeParam(s.patch.engine);
            float level = 1.0f;
            if (volIndex >= 0 && volIndex < params.count)
                level = params.end[volIndex];
            if (!std::isfinite(level) || level < 0.0f)
                level = 0.0f;
            std::memset(gVoiceL, 0, sizeof(gVoiceL));
            std::memset(gVoiceR, 0, sizeof(gVoiceR));
            const bool sounding =
              s.engine->render(voice.eng, params, level, 0.0f, gVoiceL, gVoiceR);
            if (!sounding)
            {
                silenceVoice(voice);
                continue;
            }
            for (int n = 0; n < kBlock; n++)
            {
                gBusL[n] += gVoiceL[n];
                gBusR[n] += gVoiceR[n];
            }
        }

        float panL = 1.0f;
        float panR = 1.0f;
        slotPan(slot, panL, panR);
        const float gain = slotGain(slot);
        const float gL = gain * panL;
        const float gR = gain * panR;
        for (int n = 0; n < kBlock; n++)
        {
            const int32_t sampleL = int32_t(left[n]) + int32_t(gBusL[n] * gL * 32767.0f);
            const int32_t sampleR = int32_t(right[n]) + int32_t(gBusR[n] * gR * 32767.0f);
            left[n] = int16_t(sampleL > 32767 ? 32767 : (sampleL < -32768 ? -32768 : sampleL));
            right[n] = int16_t(sampleR > 32767 ? 32767 : (sampleR < -32768 ? -32768 : sampleR));
        }
    }
}

const char* otSynthSlotLabel(int slot)
{
    if (slot < 0 || slot >= kSlots)
        return "";
    return gLabel[slot];
}

#endif
