#pragma once

// OpenTracker puts the hottest ACD routines in fast RAM. The original
// Tracker's internal RAM is already the sample engine's working memory,
// so these functions stay in flash.
#define OT_FASTRUN_FN
