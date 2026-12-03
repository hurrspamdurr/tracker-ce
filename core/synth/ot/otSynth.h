#ifndef OT_SYNTH_H_
#define OT_SYNTH_H_

#include <stdint.h>

// Original Tracker synth host for the WTFM and ACD engines.
//
// Slots S1..S3 are instruments 64..66. They are not stored in project.mt.
// Each slot's patch is project.os1 / project.os2 / project.os3 beside
// project.mt (a Tracker Mini .patch file). When that file is absent the
// slot tries Patches/WTFM/S1.patch, Patches/ACD/S2.patch or
// Patches/WTFM/S3.patch, then the engine's Init patch.
//
// FX CC A..F are macros M1..M6 (latched until Stop). Step volume is macro
// M7. The patch says which parameter each macro moves. Four voices are
// shared by the three slots. Nothing here is placed in external RAM, and
// nothing runs from a static constructor.

void otSynthReset();
void otSynthLoadBeside(const char* projectFilePath);
bool otSynthSaveBeside(const char* projectFilePath);

void otSynthNoteOn(int slot, int note, int velocityMidi);
void otSynthNoteOff(int slot, int note);
void otSynthSetMacro(int slot, int macro, int value);
void otSynthAllNotesOff();
void otSynthRender(int16_t* left, int16_t* right);

// "S1 WTFM" / "S2 ACD". Empty string when the slot is out of range.
const char* otSynthSlotLabel(int slot);

// Slot is 0..2. Engine ids are ot::kSynthEngineWtfm and ot::kSynthEngineAcd.
int otSynthEngineId(int slot);
bool otSynthEngineAvailable(int engineId);
// Replace the slot with that engine's Init patch. False if the engine is
// not in this build.
bool otSynthSetEngine(int slot, int engineId);
bool otSynthLoadInit(int slot);
bool otSynthLoadFile(int slot, const char* path);
// Write project.osN beside Workspace/project.mt and beside the open project.
bool otSynthSaveSlot(int slot);
// Also write Patches/<ENGINE>/<name>.patch. `name` has no extension.
bool otSynthSaveNamed(int slot, const char* name);
// Fold M1..M6 into the stored parameters and return the knobs to neutral.
void otSynthBakeMacros(int slot);

const char* otSynthMacroName(int slot, int macro);
uint8_t otSynthMacroValue(int slot, int macro);
float otSynthParam(int slot, int index);
void otSynthSetParam(int slot, int index, float value);

void otSynthAudition(int slot, int velocityMidi);
void otSynthRelease(int slot);

// One slot can be held and later restored (patch browser cancel).
void otSynthHold(int slot);
void otSynthRecall();

#endif
