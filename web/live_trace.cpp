// Compact event transport for the nine-voice OPLL worklet. libvgm owns the
// command parser, device configuration, sample clock and loop boundary.
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "player/vgmplayer.hpp"
#include "utils/FileLoader.h"
#include "utils/DataLoader.h"

class LiveTrace : public VGMPlayer {
    static inline LiveTrace *active;
    std::vector<uint32_t> words;
    int reg = -1;
    static UINT8 stopLoop(PlayerBase*, void*, UINT8 event, void*) {
        return event == PLREVT_LOOP;
    }
    static void write(void*, UINT8 address, UINT8 value) {
        auto& t = *active;
        if (address == 0) { t.reg = value; return; }
        if (address != 1 || t.reg < 0 || t.reg >= 64 ||
            (t.reg == 14 && (value & 32)) || t.words.size() >= 2000004)
            throw std::runtime_error("Unsupported OPLL stream");
        t.words.push_back(t.Tick2Sample(t._fileTick));
        t.words.push_back((t.reg << 8) | value);
        t.reg = -1;
    }
public:
    bool capture(const char *output) {
        SetEventCallback(stopLoop, nullptr);
        const auto length = Tick2Sample(GetTotalTicks());
        if (!length || length > 900*44100 || Start() || _devices.size()!=1) return false;
        auto& dev = _devices[0];
        PLR_SONG_INFO info{};
        if (dev.vgmChipType != 1 || !dev.write8 || GetSongInfo(info) || info.volGain != 0x10000)
            return false;
        auto clock = GetChipClock(dev.vgmChipType, dev.chipID);
        auto& rs = dev.base.resmpl;
        if (clock < 3200000 || clock > 4000000 || rs.volumeL != rs.volumeR || rs.volumeL <= 0)
            return false;
        words = {0x314c504f, length, clock, uint32_t(rs.volumeL)};
        active = this;
        dev.write8 = write;
        if (Seek(PLAYPOS_SAMPLE, length) || reg != -1 || words.size() == 4) return false;
        Stop();
        FILE* file = std::fopen(output, "wb");
        if (!file) return false;
        auto count = std::fwrite(words.data(), sizeof(uint32_t), words.size(), file);
        return std::fclose(file)==0 && count==words.size();
    }
};

int main(int argc, char** argv) {
    if (argc!=3) return 1;
    auto* input = FileLoader_Init(argv[1]);
    if (!input) return 2;
    DataLoader_SetPreloadBytes(input, 0x100);
    if (DataLoader_Load(input)) return 3;
    LiveTrace trace;
    trace.SetSampleRate(44100);
    if (trace.LoadFile(input)) return 4;
    bool ok = false;
    try { ok = trace.capture(argv[2]); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s", e.what()); }
    trace.UnloadFile();
    DataLoader_Deinit(input);
    return ok ? 0 : 5;
}
