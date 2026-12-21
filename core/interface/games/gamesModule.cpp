#include "gamesModule.h"

#include "FT812.h"
#include "FT81x.h"
#include "Platform.h"
#include "core/interface.h"
#include "core/interfaceDefs.h"
#include "display.h"
#include "fileManager.h"
#include "nes.h"
#include "nesHost.h"
#include "core/songTimer.h"
#include "mtSequencer.h"
#include "mtStructs.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

extern int16_t* externalRamSampleMemoryBegin;

cGamesModule gamesModule;

namespace
{
constexpr int kMaxRoms = 64;
constexpr int kNameCap = 48;
constexpr int kVisible = 12;

char gNameStore[kMaxRoms * kNameCap];
char* gNames[kMaxRoms];
int gCount = 0;
int gCursor = 0;
int gTop = 0;
bool gInGame = false;
bool gSuspended = false;
bool gLent = false;
uint32_t gPrint = 0;
uint32_t gTailUsed = 0;
uint8_t gKeys = 0;
char gStatus[48] = "Put .nes files in Games/";
Platform* gPlatform = nullptr;

bool endsWithNes(const char* name)
{
    const size_t n = strlen(name);
    if (n < 5 || name[0] == '.')
        return false;
    const char* ext = name + n - 4;
    return (ext[0] == '.') && (ext[1] == 'n' || ext[1] == 'N') && (ext[2] == 'e' || ext[2] == 'E') &&
           (ext[3] == 's' || ext[3] == 'S');
}

FileSystem* fs()
{
    return gPlatform ? gPlatform->getFileSystem() : nullptr;
}

void scanRoms()
{
    gCount = 0;
    FileSystem* disk = fs();
    if (disk == nullptr || !disk->isSdCardInserted())
    {
        snprintf(gStatus, sizeof(gStatus), "No SD card");
        return;
    }
    if (!disk->exists("Games"))
        disk->mkdir(0, "Games");
    int count = kMaxRoms;
    disk->listDirContents("Games",
                          FileSystem::DirContentType::kFiles,
                          [](const char* name) { return endsWithNes(name); },
                          gNameStore,
                          int(sizeof(gNameStore)),
                          kNameCap,
                          count,
                          gNames);
    gCount = count < 0 ? 0 : count;
    if (gCursor >= gCount)
        gCursor = gCount > 0 ? gCount - 1 : 0;
    if (gCount == 0)
        snprintf(gStatus, sizeof(gStatus), "No games in Games/");
    else
        snprintf(gStatus, sizeof(gStatus), "Play starts the selected ROM");
}

void drawBrowser()
{
    display.beginScreen();
    API_VERTEX_FORMAT(0);
    API_CLEAR_COLOR(0x000000);
    API_CLEAR(1, 1, 1);
    API_COLOR(0xFFFFFF);
    API_CMD_TEXT(400, 24, 29, OPT_CENTER, "Games");
    API_CMD_TEXT(400, 56, 27, OPT_CENTER, gStatus);
    if (gCursor < gTop)
        gTop = gCursor;
    if (gCursor >= gTop + kVisible)
        gTop = gCursor - kVisible + 1;
    for (int row = 0; row < kVisible; row++)
    {
        const int index = gTop + row;
        if (index >= gCount)
            break;
        API_COLOR(index == gCursor ? 0xFFFFFF : 0x888888);
        API_CMD_TEXT(180, 90 + row * 26, 28, 0, gNames[index]);
    }
    API_COLOR(0xAAAAAA);
    API_CMD_TEXT(400, 430, 27, OPT_CENTER, "Up/Down or encoder    Play starts    Game leaves");
    API_CMD_TEXT(400, 456, 27, OPT_CENTER, "In game: arrows, F2 A, F1 B, Play Start, Rec Select");
    display.showScreen();
}

void stopTransport()
{
    if (!sequencer.isStop())
        sequencer.stop();
}

bool chooseArena(uint32_t need, uint8_t*& arena, uint32_t& cap)
{
    const uint32_t used = mtProject.used_memory;
    if (used + need <= SAMPLE_MEMORY_SIZE)
    {
        arena = reinterpret_cast<uint8_t*>(externalRamSampleMemoryBegin) + used;
        cap = SAMPLE_MEMORY_SIZE - used;
        gLent = false;
        gTailUsed = used;
        return true;
    }
    if (SAMPLE_MEMORY_SIZE < need)
        return false;
    stopTransport();
    arena = reinterpret_cast<uint8_t*>(externalRamSampleMemoryBegin);
    cap = SAMPLE_MEMORY_SIZE;
    gLent = true;
    return true;
}

void returnSamples()
{
    if (!gLent)
        return;
    gLent = false;
    newFileManager.reloadSamplesFromWorkspace();
}

void leaveGame(bool end)
{
    nesHostSetAudioActive(false);
    gInGame = false;
    gKeys = 0;
    nesHostSetPad(0);
    if (end)
    {
        nesHostUnload();
        gSuspended = false;
        returnSamples();
    }
    else
    {
        gSuspended = nesHostLoaded();
        gPrint = nesHostFingerprint();
    }
}

void launch()
{
    if (gCount <= 0 || gCursor < 0 || gCursor >= gCount)
        return;
    char path[80];
    snprintf(path, sizeof(path), "Games/%s", gNames[gCursor]);
    FileSystem* disk = fs();
    if (disk == nullptr)
        return;
    stopTransport();

    auto opened = disk->openFile(path, FileSystem::kRead);
    if (!std::get<0>(opened))
    {
        snprintf(gStatus, sizeof(gStatus), "Cannot open the ROM file");
        drawBrowser();
        return;
    }
    const size_t size = disk->getFileSize(std::get<1>(opened));
    disk->closeFile(std::get<1>(opened), false);
    if (size == 0 || size > kNesMaxRomBytes)
    {
        snprintf(gStatus, sizeof(gStatus), size > kNesMaxRomBytes ? "ROM file too large" : "Cannot read the ROM file");
        drawBrowser();
        return;
    }

    uint8_t* arena = nullptr;
    uint32_t cap = 0;
    if (!chooseArena(nesHostArenaBytes(uint32_t(size)), arena, cap))
    {
        snprintf(gStatus, sizeof(gStatus), "Not enough memory for this game");
        drawBrowser();
        return;
    }
    if (!nesHostLoad(disk, path, arena, cap))
    {
        snprintf(gStatus, sizeof(gStatus), "%s", nesHostError());
        returnSamples();
        drawBrowser();
        return;
    }
    gInGame = true;
    gSuspended = false;
    gKeys = 0;
    nesHostSetPad(0);
    nesHostInvalidate();
    nesHostResync(gPlatform->getTimer()->micros());
    nesHostSetAudioActive(true);
}

uint8_t padBit(uint8_t button)
{
    switch (button)
    {
        case interfaceButtonUp: return ot::games::Nes::kUp;
        case interfaceButtonDown: return ot::games::Nes::kDown;
        case interfaceButtonLeft: return ot::games::Nes::kLeft;
        case interfaceButtonRight: return ot::games::Nes::kRight;
        case interfaceButton1: return ot::games::Nes::kA;
        case interfaceButton0: return ot::games::Nes::kB;
        case interfaceButtonPlay: return ot::games::Nes::kStart;
        case interfaceButtonRec: return ot::games::Nes::kSelect;
        default: return 0;
    }
}

void onButton(uint8_t button, uint8_t state)
{
    if (gInGame)
    {
        if (button == interfaceButton7 && state == buttonPress)
        {
            leaveGame(true);
            scanRoms();
            drawBrowser();
            return;
        }
        const uint8_t bit = padBit(button);
        if (bit == 0 || state == buttonHold)
            return;
        if (state == buttonPress)
            gKeys = uint8_t(gKeys | bit);
        else
            gKeys = uint8_t(gKeys & ~bit);
        nesHostSetPad(gKeys);
        return;
    }

    if (state != buttonPress)
        return;
    if (button == interfaceButtonUp && gCount > 0)
        gCursor = gCursor > 0 ? gCursor - 1 : 0;
    else if (button == interfaceButtonDown && gCount > 0)
        gCursor = gCursor + 1 < gCount ? gCursor + 1 : gCount - 1;
    else if (button == interfaceButtonPlay)
        launch();
    else if (button == interfaceButton7 || button == interfaceButtonGame)
    {
        uint8_t previous = interfaceButtonPattern;
        gamesModule.eventFunct(eventSwitchToPreviousModule, &gamesModule, &previous, 0);
        return;
    }
    drawBrowser();
}

void onEncoder(int16_t delta)
{
    if (gInGame || gCount <= 0)
        return;
    if (delta > 5)
        delta = 5;
    if (delta < -5)
        delta = -5;
    gCursor += delta;
    if (gCursor < 0)
        gCursor = 0;
    if (gCursor >= gCount)
        gCursor = gCount - 1;
    drawBrowser();
}
} // namespace

void nesHostDrawFrame();

bool gamesOwnsDisplay()
{
    return gamesModule.ownsDisplay();
}

void cGamesModule::initDisplayControls()
{
    display.hideAllControls();
    titleBar->hide();
    songTimer.hide();
}

void cGamesModule::start(uint32_t)
{
    active_ = true;
    moduleRefresh = 1;
    gPlatform = platform;
    ip->setButtonObj(interfaceButtonUp, onButton);
    ip->setButtonObj(interfaceButtonDown, onButton);
    ip->setButtonObj(interfaceButtonLeft, onButton);
    ip->setButtonObj(interfaceButtonRight, onButton);
    ip->setButtonObj(interfaceButton0, onButton);
    ip->setButtonObj(interfaceButton1, onButton);
    ip->setButtonObj(interfaceButton7, onButton);
    ip->setButtonObj(interfaceButtonPlay, onButton);
    ip->setButtonObj(interfaceButtonRec, onButton);
    ip->setButtonObj(interfaceButtonGame, onButton);
    ip->setPotObj(interfacePot0, onEncoder);

    if (gSuspended && nesHostLoaded() && !gLent && mtProject.used_memory == gTailUsed &&
        nesHostFingerprint() == gPrint)
    {
        gInGame = true;
        gSuspended = false;
        nesHostInvalidate();
        nesHostResync(platform->getTimer()->micros());
        nesHostSetAudioActive(true);
        return;
    }
    if (gSuspended)
        leaveGame(true);
    scanRoms();
    drawBrowser();
}

void cGamesModule::stop()
{
    if (gInGame)
        leaveGame(gLent);
    active_ = false;
    moduleRefresh = 0;
}

void cGamesModule::update()
{
    if (!gInGame)
        return;
    if (nesHostJammed())
    {
        leaveGame(true);
        snprintf(gStatus, sizeof(gStatus), "The game stopped");
        scanRoms();
        drawBrowser();
        return;
    }
    if (nesHostService(platform->getTimer()->micros()))
    {
        nesHostUpload();
        nesHostDrawFrame();
    }
}
