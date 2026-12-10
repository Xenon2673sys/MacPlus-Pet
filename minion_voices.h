#pragma once
#include <Arduino.h>

// Voci Minion estratte dal WAV utente (16 kHz, 8-bit signed PCM in PROGMEM ? compilazione istantanea!)
// 0:Aaah 1:Hehehe 2:NoNoKevin 3:MiNaDuA 4:HahahaMiNaDuA 5:Huh? 6:BaKaOh 7:Aaaah! 8:Hedeva 9:Tikiria 10:Banana!
static const uint8_t MINION_CLIP_COUNT = 11;
extern const uint32_t minionClipOffset[MINION_CLIP_COUNT] PROGMEM;
extern const uint16_t minionClipLen[MINION_CLIP_COUNT] PROGMEM;
extern const char minionPcmRaw[] PROGMEM;
#define minionPcmData ((const int8_t*)minionPcmRaw)