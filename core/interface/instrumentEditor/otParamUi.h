#ifndef OT_PARAM_UI_H_
#define OT_PARAM_UI_H_

#include <stdint.h>

// Edit Patch sections for the original Tracker. Pads 0-3, 12-15, 24-27 and
// 36-39 are the 4x4 grid (section = row * 4 + column).

int otSectionCount(int engineId);
const char* otSectionName(int engineId, int section);
// Returns the macro index (0..6) when this section is a macro, else -1.
int otSectionMacro(int engineId, int section);
int otSectionParamCount(int engineId, int section);
int otSectionParamIndex(int engineId, int section, int row);
const char* otParamLabel(int engineId, int index);
void otFormatParam(int engineId, int index, float value, char* out, int cap);
float otStepParam(int engineId, int index, float value, int delta);

#endif
