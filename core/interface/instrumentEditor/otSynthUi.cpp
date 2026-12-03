#ifndef PLATFORM_IMX

#include "instrumentEditor/instrumentEditor.h"

#include "fileManager.h"
#include "formats/patch_pb.h"
#include "mtPadBoard.h"
#include "mtPadsBacklight.h"
#include "otSynth.h"

#include <cctype>
#include <cstdio>
#include <cstring>

// Patch browser and macro page for instruments S1..S3.
// The Params key (already the instrument screen) cycles these pages.
// Screen buttons sit on the bottom row, one per column.

static void cbOtEncoder(int16_t value);
static void cbOtLeft();
static void cbOtRight();
static void cbOtUp();
static void cbOtDown();
static void cbOtButton(uint8_t button, uint8_t state);
static void cbOtPads(uint8_t pad, uint8_t state, int16_t velo);

namespace {

constexpr int kMaxFiles = 36;
constexpr int kNameCap = 28;

int gSlot = 0;
bool gSession = false;
bool gDirty = false;
bool gNaming = false;
int gSel = 0;
int gMacroSel = 0;
int gAudition = 100;
int gFileCount = 0;
char gFileStore[kMaxFiles * kNameCap];
char* gFiles[kMaxFiles];
char gRows[40][40];
char* gRowPtr[40];
int gRowCount = 0;
char gSavedName[3][17];

int slotNow()
{
    int slot = int(mtProject.values.lastUsedInstrument) - SYNTH_INSTRUMENTS_START_IDX;
    if (slot < 0 || slot >= 3)
        slot = 0;
    return slot;
}

void rememberSlot()
{
    mtProject.values.lastUsedInstrument = uint8_t(SYNTH_INSTRUMENTS_START_IDX + gSlot);
}

void cleanName(char* dst, const char* src)
{
    int n = 0;
    if (src)
    {
        for (int i = 0; src[i] && n < 16; i++)
        {
            const unsigned char c = (unsigned char)src[i];
            if (std::isalnum(c) || c == '-' || c == '_' || c == ' ')
                dst[n++] = char(c);
        }
    }
    if (n == 0)
    {
        std::snprintf(dst, 17, "S%d", gSlot + 1);
        return;
    }
    dst[n] = 0;
}

bool patchExt(const char* name)
{
    const size_t n = std::strlen(name);
    if (n < 7)
        return false;
    const char* ext = name + n - 6;
    return ext[0] == '.' && (ext[1] == 'p' || ext[1] == 'P') &&
           (ext[2] == 'a' || ext[2] == 'A') && (ext[3] == 't' || ext[3] == 'T') &&
           (ext[4] == 'c' || ext[4] == 'C') && (ext[5] == 'h' || ext[5] == 'H');
}

void scanFiles()
{
    gFileCount = 0;
    FileSystem* fs = newFileManager.getFileSystem();
    if (!fs)
        return;
    const char* engine = ot::patchEngineName(otSynthEngineId(gSlot));
    if (!engine)
        return;
    char dir[40];
    std::snprintf(dir, sizeof(dir), "Patches/%s", engine);
    if (!fs->exists(dir))
        return;
    int count = kMaxFiles;
    fs->listDirContents(
      dir,
      FileSystem::DirContentType::kFiles,
      [](const char* name) { return patchExt(name); },
      gFileStore,
      int(sizeof(gFileStore)),
      kNameCap,
      count,
      gFiles);
    gFileCount = count < 0 ? 0 : count;
}

void markDirty()
{
    if (!gSession)
    {
        otSynthHold(gSlot);
        gSession = true;
    }
    else if (!gDirty)
        otSynthHold(gSlot);
    gDirty = true;
}

void revertSession()
{
    if (gSession && gDirty)
        otSynthRecall();
    else if (gSession)
        otSynthNoteOff(gSlot, 60);
    gSession = false;
    gDirty = false;
    gNaming = false;
}

void commitSession()
{
    gDirty = false;
    gSession = true;
    otSynthHold(gSlot);
}

void audition()
{
    otSynthAudition(gSlot, gAudition);
}

void applyBrowseRow()
{
    if (gSel <= 0)
    {
        audition();
        return;
    }
    markDirty();
    if (gSel == 1)
    {
        otSynthLoadInit(gSlot);
        gSavedName[gSlot][0] = 0;
    }
    else if (gSel - 2 < gFileCount)
    {
        const char* engine = ot::patchEngineName(otSynthEngineId(gSlot));
        char path[72];
        std::snprintf(path, sizeof(path), "Patches/%s/%s", engine ? engine : "WTFM", gFiles[gSel - 2]);
        if (otSynthLoadFile(gSlot, path))
        {
            char bare[17];
            std::snprintf(bare, sizeof(bare), "%s", gFiles[gSel - 2]);
            char* dot = std::strrchr(bare, '.');
            if (dot)
                *dot = 0;
            cleanName(gSavedName[gSlot], bare);
        }
    }
    audition();
}

void toggleEngine()
{
    const int now = otSynthEngineId(gSlot);
    const int next =
      now == ot::kSynthEngineWtfm ? ot::kSynthEngineAcd : ot::kSynthEngineWtfm;
    if (!otSynthEngineAvailable(next))
        return;
    markDirty();
    otSynthSetEngine(gSlot, next);
    gSavedName[gSlot][0] = 0;
    gSel = 1;
    scanFiles();
    audition();
}

bool persistSlot(bool named)
{
    bool ok = true;
    if (named)
    {
        char name[17];
        if (gSavedName[gSlot][0])
            std::snprintf(name, sizeof(name), "%s", gSavedName[gSlot]);
        else
            std::snprintf(name, sizeof(name), "S%d", gSlot + 1);
        ok = otSynthSaveNamed(gSlot, name);
    }
    else
        ok = otSynthSaveSlot(gSlot);
    if (ok)
        commitSession();
    return ok;
}

void rebuildBrowse()
{
    std::snprintf(gRows[0], 40, "Keep");
    gRowPtr[0] = gRows[0];
    std::snprintf(gRows[1], 40, "Init");
    gRowPtr[1] = gRows[1];
    gRowCount = 2;
    for (int i = 0; i < gFileCount && gRowCount < 40; i++)
    {
        std::snprintf(gRows[gRowCount], 40, "%s", gFiles[i]);
        gRowPtr[gRowCount] = gRows[gRowCount];
        gRowCount++;
    }
    if (gSel >= gRowCount)
        gSel = gRowCount - 1;
    if (gSel < 0)
        gSel = 0;
}

void rebuildMacros()
{
    gRowCount = 7;
    for (int i = 0; i < 7; i++)
    {
        const char* name = otSynthMacroName(gSlot, i);
        if (i < 6)
            std::snprintf(gRows[i], 40, "M%d %-12.12s %3d", i + 1, name, int(otSynthMacroValue(gSlot, i)));
        else
            std::snprintf(gRows[i], 40, "M7 %-12.12s %3d", name, gAudition);
        gRowPtr[i] = gRows[i];
    }
}

} // namespace

void cInstrumentEditor::otSynthPrepare(bool freshSlot)
{
    const int slot = slotNow();
    if (!keyboardManager.getState())
        gNaming = false;
    if (freshSlot && gSession && (gDirty || slot != gSlot))
        revertSession();
    gSlot = slot;
    rememberSlot();
    if (!gSession)
    {
        otSynthHold(gSlot);
        gSession = true;
        gDirty = false;
        gSel = 0;
        gMacroSel = 0;
    }
    scanFiles();
}

void cInstrumentEditor::otSynthFinish()
{
    if (!gSession && !gNaming)
        return;
    if (keyboardManager.getState())
        keyboardManager.deactivateKeyboard();
    gNaming = false;
    revertSession();
}

void cInstrumentEditor::showOtSynthScreen()
{
    showTitleBar();

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(barControl[i]);
        display.setControlHide(ccNameListControl[i]);
        display.setControlHide(label[i]);
        display.setControlText2(label[i], "");
        display.setControlStyle2(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlPosition(label[i], (800 / 8) * i + (800 / 16), 424);
    }
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);
    display.setControlHide(filterModeListControl);
    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(paramsListControl);
    display.setControlHide(modelListControl);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(noteLabel);
    display.setControlHide(blankSpaceCover[0]);
    display.setControlHide(blankSpaceCover[1]);
    display.setControlHide(imgGridControl);
    display.setControlHide(frameControl);

    const char* captions[8] = {"", "", "", "", "", "", "", ""};
    if (gNaming)
    {
        captions[0] = "Type";
        captions[6] = "Cancel";
        captions[7] = "Save";
    }
    else if (mode == mtInstEditModeOtBrowse)
    {
        captions[0] = "Engine";
        captions[1] = "Load";
    }
    else
    {
        captions[0] = "Save";
        captions[1] = "Save As";
    }
    for (int i = 0; i < 8; i++)
    {
        if (!captions[i][0])
            continue;
        display.setControlText(label[i], captions[i]);
        display.setControlShow(label[i]);
        display.refreshControl(label[i]);
    }

    if (mode == mtInstEditModeOtBrowse)
        rebuildBrowse();
    else
        rebuildMacros();

    list1Data.linesCount = 12;
    list1Data.length = uint16_t(gRowCount);
    list1Data.start = int16_t(mode == mtInstEditModeOtBrowse ? gSel : gMacroSel);
    list1Data.data = gRowPtr;
    list1Data.lineWidthMax = 640;
    list1Data.lineTextLenMax = 36;
    display.setControlPosition(list1Control, 8, 36);
    display.setControlSize(list1Control, 784, 380);
    display.setControlData(list1Control, &list1Data);
    display.setControlValue(list1Control, list1Data.start);
    display.setControlShow(list1Control);
    display.refreshControl(list1Control);

    display.setControlValue(bgLabel, 255);
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);
    display.synchronizeRefresh();
}

void cInstrumentEditor::bindOtSynthButtons()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();
    for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++)
        ip->setButtonObj(i, cbOtButton);
    ip->setPotObj(interfacePot0, cbOtEncoder);
    ip->setButtonObj(interfaceButtonLeft, buttonPress, cbOtLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, cbOtRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, cbOtUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, cbOtDown);
    ip->clearButton(interfaceButtonDelete);
    ip->clearButton(interfaceButtonInsert);
    ip->setPadsGlobal(cbOtPads);
}

void cInstrumentEditor::otSynthEncoder(int value)
{
    if (gNaming || value == 0)
        return;
    if (mode == mtInstEditModeOtBrowse)
    {
        const int next = gSel + value;
        if (next < 0 || next >= gRowCount || next == gSel)
            return;
        gSel = next;
        applyBrowseRow();
        showOtSynthScreen();
        return;
    }
    if (gMacroSel < 6)
    {
        int v = int(otSynthMacroValue(gSlot, gMacroSel)) + value;
        if (v < 0)
            v = 0;
        if (v > 127)
            v = 127;
        otSynthSetMacro(gSlot, gMacroSel, v);
    }
    else
    {
        gAudition += value;
        if (gAudition < 1)
            gAudition = 1;
        if (gAudition > 127)
            gAudition = 127;
    }
    audition();
    showOtSynthScreen();
}

void cInstrumentEditor::otSynthUpDown(int dir)
{
    if (gNaming)
        return;
    if (mode == mtInstEditModeOtBrowse)
    {
        otSynthEncoder(dir);
        return;
    }
    gMacroSel += dir;
    if (gMacroSel < 0)
        gMacroSel = 0;
    if (gMacroSel > 6)
        gMacroSel = 6;
    showOtSynthScreen();
}

void cInstrumentEditor::otSynthOtherSlot(int dir)
{
    if (gNaming)
        return;
    revertSession();
    gSlot = (gSlot + dir + 3) % 3;
    rememberSlot();
    otSynthHold(gSlot);
    gSession = true;
    gDirty = false;
    gSel = 0;
    gMacroSel = 0;
    scanFiles();
    titleBar->showCurrentInstrumentOnRightLabel();
    showOtSynthScreen();
}

void cInstrumentEditor::otSynthButton(uint8_t button, uint8_t state)
{
    if (state != buttonPress)
        return;
    if (gNaming)
    {
        if (button == interfaceButton0)
            keyboardManager.confirmKey();
        else if (button == interfaceButton6)
        {
            keyboardManager.deactivateKeyboard();
            gNaming = false;
            showOtSynthScreen();
        }
        else if (button == interfaceButton7)
        {
            cleanName(gSavedName[gSlot], keyboardManager.getName());
            keyboardManager.deactivateKeyboard();
            gNaming = false;
            if (mode == mtInstEditModeOtMacro)
                otSynthBakeMacros(gSlot);
            const bool ok = persistSlot(true);
            titleBar->setTitle(ok ? "Patch saved" : "Save failed");
            showOtSynthScreen();
        }
        return;
    }
    if (mode == mtInstEditModeOtBrowse)
    {
        if (button == interfaceButton0)
        {
            toggleEngine();
            titleBar->showCurrentInstrumentOnRightLabel();
            showOtSynthScreen();
        }
        else if (button == interfaceButton1)
        {
            const bool ok = persistSlot(false);
            titleBar->setTitle(ok ? "Patch loaded into project" : "Load failed");
            showOtSynthScreen();
        }
        return;
    }
    if (button == interfaceButton0)
    {
        otSynthBakeMacros(gSlot);
        const bool ok = persistSlot(true);
        titleBar->setTitle(ok ? "Patch saved" : "Save failed");
        showOtSynthScreen();
    }
    else if (button == interfaceButton1)
    {
        char seed[17];
        if (gSavedName[gSlot][0])
            std::snprintf(seed, sizeof(seed), "%s", gSavedName[gSlot]);
        else
            std::snprintf(seed, sizeof(seed), "S%d", gSlot + 1);
        keyboardManager.fillName(seed);
        keyboardManager.activateKeyboard(16);
        gNaming = true;
        showOtSynthScreen();
    }
}

void cInstrumentEditor::otSynthPads(uint8_t pad, uint8_t state, int16_t velo)
{
    if (gNaming || keyboardManager.getState())
    {
        keyboardManager.onPadChange(pad, state);
        return;
    }
    if (state == buttonPress)
    {
        padsBacklight.setFrontLayer(1, mtConfig.values.padsLightFront, pad);
        const uint8_t note = mtPadBoard.getNoteFromPad(pad, false);
        sequencer.handleNoteOn(Sequencer::GRID_OUTSIDE_PATTERN, note, velo < 0 ? gAudition : velo, pad);
    }
    else if (state == buttonRelease)
    {
        const uint8_t note = mtPadBoard.getNoteFromPad(pad, false);
        sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, note, 0, pad);
    }
}

static void cbOtEncoder(int16_t value)
{
    int step = value;
    if (interfaceGlobals.invertValForList)
        step = -step;
    instrumentEditor.otSynthEncoder(step);
}
static void cbOtLeft()
{
    instrumentEditor.otSynthOtherSlot(-1);
}
static void cbOtRight()
{
    instrumentEditor.otSynthOtherSlot(1);
}
static void cbOtUp()
{
    instrumentEditor.otSynthUpDown(-1);
}
static void cbOtDown()
{
    instrumentEditor.otSynthUpDown(1);
}
static void cbOtButton(uint8_t button, uint8_t state)
{
    instrumentEditor.otSynthButton(button, state);
}
static void cbOtPads(uint8_t pad, uint8_t state, int16_t velo)
{
    instrumentEditor.otSynthPads(pad, state, velo);
}

#endif
