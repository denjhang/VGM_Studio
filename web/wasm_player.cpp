// The browser owns the input bytes until close. libvgm handles VGM command
// timing, ROM transfers, linked devices, mixing and sample-rate conversion.
#include <emscripten/emscripten.h>
#include <cstdint>
#include <memory>
#include "emu/SoundEmu.h"
#include "player/playera.hpp"
#include "player/vgmplayer.hpp"
#include "utils/MemoryLoader.h"
#include "utils/DataLoader.h"

namespace {
constexpr unsigned capacity = 4096;
int16_t pcm[capacity * 2];
DATA_LOADER* input = nullptr;
std::unique_ptr<PlayerA> player;
}

extern "C" {
EMSCRIPTEN_KEEPALIVE const char* device_name(unsigned id) {
    if (id > 255) return nullptr;
    return SndEmu_GetDevName(id, 0, nullptr);
}

EMSCRIPTEN_KEEPALIVE const char* device_core(unsigned id, unsigned index) {
    if (id > 255) return nullptr;
    const auto* decl = SndEmu_GetDevDecl(id, nullptr, 0);
    if (!decl) return nullptr;
    for (unsigned i = 0; decl->cores[i]; ++i)
        if (i == index) return decl->cores[i]->author;
    return nullptr;
}

EMSCRIPTEN_KEEPALIVE void song_close() {
    player.reset();
    if (input) DataLoader_Deinit(input);
    input = nullptr;
}

EMSCRIPTEN_KEEPALIVE unsigned song_open(const uint8_t* bytes, unsigned length) {
    song_close();
    if (!bytes || !length || length > 32*1024*1024) return 0;
    input = MemoryLoader_Init(bytes, length);
    if (!input) return 0;
    DataLoader_SetPreloadBytes(input, 0x100);
    if (DataLoader_Load(input)) return 0;
    player.reset(new PlayerA);
    player->RegisterPlayerEngine(new VGMPlayer);
    if (player->SetOutputSettings(44100, 2, 16, capacity)) return 0;
    auto cfg = player->GetConfiguration();
    cfg.masterVol = 0x10000;
    cfg.loopCount = 1;
    cfg.fadeSmpls = cfg.endSilenceSmpls = 0;
    cfg.pbSpeed = 1;
    player->SetConfiguration(cfg);
    if (player->LoadFile(input) || player->Start()) return 0;
    auto* engine = player->GetPlayer();
    return engine ? engine->Tick2Sample(engine->GetTotalPlayTicks(1)) : 0;
}

EMSCRIPTEN_KEEPALIVE unsigned song_render(unsigned frames) {
    if (!player || frames > capacity) return 0;
    return player->Render(frames * 4, pcm) / 4;
}

EMSCRIPTEN_KEEPALIVE const int16_t* song_pcm() { return pcm; }
}
