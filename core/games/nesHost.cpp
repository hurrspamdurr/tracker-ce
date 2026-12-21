#include "nesHost.h"

#include "DisplayDriver.h"
#include "FT812.h"
#include "FT81x.h"
#include "Platform.h"
#include "display.h"
#include "nes.h"

#include <string.h>

#ifndef PLATFORM_IMX

namespace
{
constexpr uint32_t kRingSamples = 4096;
constexpr int kMaxFramesPerPass = 4;

ot::games::Nes gNes;
uint8_t* gArena = nullptr;
uint8_t* gFrame = nullptr;
int16_t* gFrameAudio = nullptr;
uint64_t gSpriteLines[ot::games::Nes::kHeight];
int16_t gRing[kRingSamples];
volatile uint32_t gWr = 0;
volatile uint32_t gRd = 0;
volatile bool gAudioOn = false;
int16_t gLast = 0;
bool gLoaded = false;
bool gStarted = false;
uint32_t gLastUs = 0;
int32_t gAccUs = 0;
uint32_t gPrintBytes = 0;
char gError[48] = {};

uint32_t align16(uint32_t n)
{
    return (n + 15u) & ~15u;
}

void setError(const char* text)
{
    strncpy(gError, text, sizeof(gError) - 1);
    gError[sizeof(gError) - 1] = 0;
}

constexpr uint32_t kFrameRamG = 1024u * 1024u - 256u * 240u;
constexpr int kFrameX = 144;

void pushAudio(uint32_t count)
{
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t next = (gWr + 1u) & (kRingSamples - 1u);
        if (next == gRd)
            break;
        gRing[gWr] = gFrameAudio[i];
        gWr = next;
    }
}
} // namespace

uint32_t nesHostArenaBytes(uint32_t romBytes)
{
    uint32_t n = align16(romBytes);
    n += ot::games::Nes::kChrRamBytes;
    n += ot::games::Nes::kPrgRamBytes;
    n += ot::games::Nes::kVramExtraBytes;
    n += ot::games::Nes::kAudioCap * sizeof(int16_t);
    n += uint32_t(ot::games::Nes::kWidth * ot::games::Nes::kHeight);
    return align16(n) + 16u;
}

bool nesHostLoad(FileSystem* fs, const char* path, uint8_t* arena, uint32_t arenaCap)
{
    nesHostUnload();
    gError[0] = 0;
    if (fs == nullptr || path == nullptr || arena == nullptr)
    {
        setError("Cannot open the ROM file");
        return false;
    }

    auto opened = fs->openFile(path, FileSystem::kRead);
    if (!std::get<0>(opened))
    {
        setError("Cannot open the ROM file");
        return false;
    }
    FileSystem::FileHandle handle = std::get<1>(opened);
    const size_t size = fs->getFileSize(handle);
    if (size < 16 || size > kNesMaxRomBytes || nesHostArenaBytes(uint32_t(size)) > arenaCap)
    {
        fs->closeFile(handle, false);
        setError(size > kNesMaxRomBytes ? "ROM file too large" : "Cannot read the ROM file");
        return false;
    }

    size_t got = 0;
    while (got < size)
    {
        const int32_t n = fs->readFile(arena + got, size - got, handle);
        if (n <= 0)
            break;
        got += size_t(n);
    }
    fs->closeFile(handle, false);
    if (got != size)
    {
        setError("Cannot read the ROM file");
        return false;
    }

    uint32_t off = align16(uint32_t(size));
    uint8_t* chr = arena + off;
    off += ot::games::Nes::kChrRamBytes;
    uint8_t* prg = arena + off;
    off += ot::games::Nes::kPrgRamBytes;
    uint8_t* vram = arena + off;
    off += ot::games::Nes::kVramExtraBytes;
    gFrameAudio = reinterpret_cast<int16_t*>(arena + off);
    off += ot::games::Nes::kAudioCap * sizeof(int16_t);
    gFrame = arena + off;

    ot::games::NesMemory mem;
    mem.chrRam = chr;
    mem.prgRam = prg;
    mem.vramExtra = vram;
    mem.audio = gFrameAudio;
    mem.spriteLines = gSpriteLines;

    const ot::games::NesError err = gNes.load(arena, uint32_t(size), mem);
    if (err != ot::games::NesError::Ok)
    {
        setError(ot::games::nesErrorText(err));
        gNes.unload();
        return false;
    }

    uint8_t lut[64];
    ot::games::Nes::rgb332Lut(lut);
    gNes.setPalette(lut);
    gNes.setSampleRate(44118);
    gNes.markAllDirty();
    gArena = arena;
    gPrintBytes = uint32_t(size) + ot::games::Nes::kChrRamBytes + ot::games::Nes::kPrgRamBytes;
    gLoaded = true;
    gWr = gRd = 0;
    gLast = 0;
    gStarted = false;
    return true;
}

void nesHostUnload()
{
    gAudioOn = false;
    gLoaded = false;
    gNes.unload();
    gArena = nullptr;
    gFrame = nullptr;
    gFrameAudio = nullptr;
}

bool nesHostLoaded()
{
    return gLoaded;
}

bool nesHostJammed()
{
    return gLoaded && gNes.jammed();
}

const char* nesHostError()
{
    return gError;
}

void nesHostSetPad(uint8_t bits)
{
    gNes.setPad(bits);
}

void nesHostResync(uint32_t nowUs)
{
    gLastUs = nowUs;
    gAccUs = 0;
    gStarted = true;
}

bool nesHostService(uint32_t nowUs)
{
    if (!gLoaded || gNes.jammed())
        return false;
    if (!gStarted)
        nesHostResync(nowUs);

    gAccUs += int32_t(nowUs - gLastUs);
    gLastUs = nowUs;
    int due = 0;
    while (gAccUs >= int32_t(ot::games::Nes::kFrameUs) && due < kMaxFramesPerPass)
    {
        gAccUs -= int32_t(ot::games::Nes::kFrameUs);
        due++;
    }
    if (due == 0)
        return false;
    if (gAccUs > int32_t(ot::games::Nes::kFrameUs) * kMaxFramesPerPass)
        gAccUs = 0;

    bool drew = false;
    for (int i = 0; i < due; i++)
    {
        const bool last = i == due - 1;
        if (!gNes.runFrame(last ? gFrame : nullptr))
            return drew;
        pushAudio(gNes.audioCount());
        drew = drew || last;
    }
    return drew;
}

void nesHostUpload()
{
    if (!gLoaded || gFrame == nullptr)
        return;
    DisplayDriver* driver = display.getDisplayDriver();
    if (driver == nullptr)
        return;
    for (int y = 0; y < ot::games::Nes::kHeight; y++)
    {
        if (!gNes.rowDirty(y))
            continue;
        driver->writeDataRAMG(gFrame + y * ot::games::Nes::kWidth,
                              ot::games::Nes::kWidth,
                              kFrameRamG + uint32_t(y * ot::games::Nes::kWidth));
    }
    gNes.clearDirty();
}

void nesHostInvalidate()
{
    if (gLoaded)
        gNes.markAllDirty();
}

void nesHostSetAudioActive(bool on)
{
    gAudioOn = on && gLoaded;
    if (!on)
    {
        gWr = gRd = 0;
        gLast = 0;
    }
}

bool nesHostAudioActive()
{
    return gAudioOn;
}

void nesHostMix(int16_t* left, int16_t* right, int frames)
{
    if (!gAudioOn || left == nullptr || right == nullptr)
        return;
    for (int i = 0; i < frames; i++)
    {
        if (gRd != gWr)
        {
            gLast = gRing[gRd];
            gRd = (gRd + 1u) & (kRingSamples - 1u);
        }
        left[i] = gLast;
        right[i] = gLast;
    }
}

uint32_t nesHostFingerprint()
{
    if (!gLoaded || gArena == nullptr)
        return 0;
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < gPrintBytes; i++)
    {
        hash ^= gArena[i];
        hash *= 16777619u;
    }
    return hash;
}

#else

uint32_t nesHostArenaBytes(uint32_t) { return 0; }
bool nesHostLoad(FileSystem*, const char*, uint8_t*, uint32_t) { return false; }
void nesHostUnload() {}
bool nesHostLoaded() { return false; }
bool nesHostJammed() { return false; }
const char* nesHostError() { return ""; }
void nesHostSetPad(uint8_t) {}
void nesHostResync(uint32_t) {}
bool nesHostService(uint32_t) { return false; }
void nesHostUpload() {}
void nesHostInvalidate() {}
void nesHostSetAudioActive(bool) {}
bool nesHostAudioActive() { return false; }
void nesHostMix(int16_t*, int16_t*, int) {}
uint32_t nesHostFingerprint() { return 0; }

#endif

// Used by the games screen. Kept here so the FT812 bitmap state stays with the upload.
void nesHostDrawFrame()
{
#ifndef PLATFORM_IMX
    constexpr uint32_t kFrameRamG = 1024u * 1024u - 256u * 240u;
    constexpr int kFrameX = 144;
    display.beginScreen();
    API_VERTEX_FORMAT(0);
    API_CLEAR_COLOR(0x000000);
    API_CLEAR(1, 1, 1);
    API_COLOR(0xFFFFFF);
    API_BITMAP_HANDLE(14);
    API_BITMAP_SOURCE(kFrameRamG);
    API_BITMAP_LAYOUT(RGB332, 256, 240);
    API_BITMAP_SIZE(NEAREST, BORDER, BORDER, 512, 480);
    API_CMD_LOADIDENTITY();
    // 8.8 scale: one screen pixel covers half a source pixel, so the frame is doubled.
    API_BITMAP_TRANSFORM_A(128);
    API_BITMAP_TRANSFORM_E(128);
    API_BEGIN(BITMAPS);
    API_VERTEX2F(kFrameX, 0);
    API_END();
    API_CMD_LOADIDENTITY();
    API_CMD_TEXT(80, 450, 27, 0, "B");
    API_CMD_TEXT(120, 450, 27, 0, "A");
    API_CMD_TEXT(700, 450, 27, 0, "Exit");
    display.showScreen();
#endif
}
