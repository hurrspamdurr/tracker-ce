#pragma once

// Original Tracker I2S block. The engines render exactly this many frames.
constexpr int kBlock = 128;
// MK66 I2S is 180 MHz * 16 / 255 / 256 = 44117.65 Hz. 44118 keeps filter
// and pitch coefficients on that clock.
constexpr int kSampleRate = 44118;
