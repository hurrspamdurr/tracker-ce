#pragma once

#include <stdint.h>

class FileSystem;

// Original Tracker NES host. The emulator core stays in nes.*. The ROM,
// cartridge RAM and framebuffer live in a caller arena taken from unused
// sample memory. Nothing here is constructed before external RAM is up.

constexpr uint32_t kNesMaxRomBytes = 0xE2000;

bool nesHostLoad(FileSystem* fs, const char* path, uint8_t* arena, uint32_t arenaCap);
void nesHostUnload();
bool nesHostLoaded();
bool nesHostJammed();
const char* nesHostError();

void nesHostSetPad(uint8_t bits);
void nesHostResync(uint32_t nowUs);
// Returns true when a new frame was drawn.
bool nesHostService(uint32_t nowUs);
void nesHostUpload();
void nesHostInvalidate();

void nesHostSetAudioActive(bool on);
bool nesHostAudioActive();
void nesHostMix(int16_t* left, int16_t* right, int frames);

uint32_t nesHostFingerprint();
uint32_t nesHostArenaBytes(uint32_t romBytes);
