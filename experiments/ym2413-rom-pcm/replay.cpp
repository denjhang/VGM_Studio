// Replay through the same libvgm PlayerA path as vgm2wav, selecting the OPLL core.
// This experiment accepts a single non-looping YM2413 device and mono output.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>
#include "player/playera.hpp"
#include "player/vgmplayer.hpp"
#include "utils/DataLoader.h"
#include "utils/FileLoader.h"
#include "emu/SoundDevs.h"
#include "emu/EmuCores.h"

static void need(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

static void replay(const char *name, const char *input, const char *output) {
    constexpr UINT32 rate = 44100, block = 2048;
    const UINT32 core = !strcmp(name, "emu2413") ? FCC_EMU_ :
        !strcmp(name, "nuked") ? FCC_NUKE : !strcmp(name, "mame") ? FCC_MAME : 0;
    need(core != 0, "Unknown core");
    need(strcmp(input, output) != 0, "Input and output must be different");
    DATA_LOADER *loader = FileLoader_Init(input);
    need(loader, "Cannot initialize input");
    DataLoader_SetPreloadBytes(loader, 0x100);
    need(!DataLoader_Load(loader), "Cannot read VGM/VGZ");
    PlayerA player;
    player.RegisterPlayerEngine(new VGMPlayer);
    need(!player.SetOutputSettings(rate, 2, 16, block), "Output settings failed");
    auto cfg = player.GetConfiguration();
    cfg.masterVol = 0x10000;
    cfg.loopCount = 1;
    cfg.fadeSmpls = cfg.endSilenceSmpls = 0;
    cfg.pbSpeed = 1.0;
    player.SetConfiguration(cfg);
    need(!player.LoadFile(loader), "Cannot load VGM");
    auto *engine = player.GetPlayer();
    const UINT32 id = PLR_DEV_ID(DEVID_YM2413, 0);
    PLR_DEV_OPTS opts;
    need(!engine->GetDeviceOptions(id, opts), "Cannot read YM2413 options");
    opts.emuCore[0] = core;
    need(!engine->SetDeviceOptions(id, opts), "Cannot set YM2413 core");
    need(!player.Start(), "Player failed to start");
    std::vector<PLR_DEV_INFO> devices;
    engine->GetSongDeviceInfo(devices);
    need(devices.size() == 1 && devices[0].type == DEVID_YM2413,
        "Expected exactly one YM2413");
    const auto &chip = devices[0];
    need(chip.core == core && chip.smplRate > 0, "Requested core not running");
    need(!engine->GetLoopTicks(), "Loops are unsupported");
    const UINT32 frames = engine->Tick2Sample(engine->GetTotalPlayTicks(1));
    need(frames && frames < (1u << 30), "Invalid frame count");
    std::vector<INT16> stereo(2 * frames);
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (UINT32 i = 0; i < frames; i += block) {
        const UINT32 bytes = 4 * std::min(block, frames - i);
        need(player.Render(bytes, stereo.data() + 2*i) == bytes, "Short render");
    }
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    player.Stop();
    player.UnloadFile();
    DataLoader_Deinit(loader);

    // Save one side only after verifying the two channels are identical.
    unsigned peak = 0, rails = 0;
    for (UINT32 i = 0; i < frames; ++i) {
        const INT16 sample = stereo[2*i];
        need(sample == stereo[2*i+1], "Stereo mismatch");
        stereo[i] = sample;
        peak = std::max(peak, static_cast<unsigned>(std::abs(int(sample))));
        rails += (sample == -32768 || sample == 32767);
    }
    std::ofstream wav(output, std::ios::binary);
    auto put32 = [&](UINT32 x) { wav.write(reinterpret_cast<const char*>(&x), 4); };
    wav.write("RIFF", 4);
    put32(36 + 2*frames);
    wav.write("WAVEfmt ", 8);
    put32(16);
    put32(0x00010001); // PCM, one channel (little endian)
    put32(rate);
    put32(2*rate);
    put32(0x00100002); // two bytes per frame, 16 bits per sample
    wav.write("data", 4);
    put32(2*frames);
    wav.write(reinterpret_cast<const char*>(stereo.data()), 2*frames);
    wav.close();
    need(bool(wav), "Cannot write output");
    std::printf("{\"core\":\"%s\",\"frames\":%u,\"renderMs\":%.6f,\"rate\":%u,"
        "\"chipRate\":%u,\"chipVolume\":%u,\"peak\":%u,\"railSamples\":%u}\n",
        name, frames, ms, rate, chip.smplRate, unsigned(chip.volume), peak, rails);
}

int main(int argc, char **argv) {
    try {
        need(argc == 4, "Usage: replay emu2413|nuked|mame input.vgm[z] output.wav");
        replay(argv[1], argv[2], argv[3]);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "replay: %s\n", e.what());
        return 1;
    }
}
