#pragma once
#include "Document.h"
#include "FuiVoice.h"

vgmstudio::Note CreateOpllNote(const vgmstudio::FuiVoice& voice, int ch, int key, int volume,
                              uint32_t start, uint32_t end, int tickRate);
std::vector<int16_t> Audition(const vgmstudio::FuiVoice& voice, int key);
std::vector<uint8_t> AuditionTrace(const vgmstudio::FuiVoice& voice, int key, int tickRate);
