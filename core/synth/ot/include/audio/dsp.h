#pragma once

// The WTFM translation unit includes this for a libcall barrier. The
// original Tracker build leaves the DSP in flash, so the barrier is empty.
#define OT_NO_LIBCALL()
