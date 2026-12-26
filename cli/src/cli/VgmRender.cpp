// VgmRender.cpp —— libvgm 的 VGMPlayer + PlayerA 把内存 VGM 渲成 PCM。
//
// 只做三件事：MemoryLoader 喂内存 → PlayerA 注册 VGMPlayer → 循环 Render。
// 不自己解 VGM 命令（那是 libvgm 的活，RULES.md E1/F2）。
#include "VgmRender.h"

#include "Utf8Path.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "player/playera.hpp"
#include "player/vgmplayer.hpp"
#include "utils/DataLoader.h"
#include "utils/MemoryLoader.h"

namespace speech {
namespace {

constexpr UINT32 kBufFrames = 2048;

}  // namespace

std::vector<int16_t> RenderVgm(const std::vector<uint8_t>& vgm, int sample_rate,
                               std::string* err, uint32_t muteMask, FILE* stream) {
    std::vector<int16_t> out;
    if (vgm.empty()) {
        if (err) *err = "empty vgm";
        return out;
    }

    DATA_LOADER* loader = MemoryLoader_Init(vgm.data(), static_cast<UINT32>(vgm.size()));
    if (!loader) {
        if (err) *err = "MemoryLoader_Init failed";
        return out;
    }
    DataLoader_SetPreloadBytes(loader, 0x100);
    if (DataLoader_Load(loader)) {
        if (err) *err = "DataLoader_Load failed";
        DataLoader_Deinit(loader);
        return out;
    }

    PlayerA player;
    player.RegisterPlayerEngine(new VGMPlayer);
    if (player.SetOutputSettings(static_cast<UINT32>(sample_rate), 2, 16, kBufFrames)) {
        if (err) *err = "unsupported sample rate";
        player.UnregisterAllPlayers();
        DataLoader_Deinit(loader);
        return out;
    }
    {
        PlayerA::Config cfg = player.GetConfiguration();
        cfg.masterVol = 0x10000;
        cfg.loopCount = 1;
        cfg.fadeSmpls = 0;
        cfg.endSilenceSmpls = 0;
        cfg.pbSpeed = 1.0;
        player.SetConfiguration(cfg);
    }
    if (player.LoadFile(loader)) {
        if (err) *err = "libvgm failed to load the vgm (not a valid VGM?)";
        player.UnregisterAllPlayers();
        DataLoader_Deinit(loader);
        return out;
    }

    player.Start();
    PlayerBase* eng = player.GetPlayer();
    if (!eng) {
        if (err) *err = "no player engine";
        player.Stop();
        player.UnloadFile();
        player.UnregisterAllPlayers();
        DataLoader_Deinit(loader);
        return out;
    }

    // Studio 编辑单芯片曲目时，直接交给 libvgm 屏蔽指定通道。
    PLR_MUTE_OPTS mute{};
    mute.chnMute[0] = muteMask;
    if (muteMask && eng->SetDeviceMuting(0, mute) != 0) {
        if (err) *err = "failed to set libvgm channel mask";
        player.Stop();
        player.UnloadFile();
        player.UnregisterAllPlayers();
        DataLoader_Deinit(loader);
        return out;
    }
    // 只播一遍，不加 fade（VGM 里没有循环点 ⇒ GetLoopTicks() == 0）
    UINT32 total = eng->Tick2Sample(eng->GetTotalPlayTicks(1));
    if (total == 0) {
        if (err) *err = "vgm has zero length";
        player.Stop();
        player.UnloadFile();
        player.UnregisterAllPlayers();
        DataLoader_Deinit(loader);
        return out;
    }

    // ★ 输出位深是 16bit，所以 PlayerA::Render 写的是**紧密排列的 int16**，
    //   不是 int32。缓冲区按字节开，再按 int16 取（原来按 int32 读会把
    //   左/右声道各半个样本拆成一条，电平虚高 ~20 dB、时长翻倍）。
    std::vector<uint8_t> buf(static_cast<size_t>(kBufFrames) * 4, 0);
    if (stream) {
        // The local bridge reads a little-endian frame count followed by S16 stereo.
        if (std::fwrite(&total, sizeof(total), 1, stream) != 1) {
            if (err) *err = "cannot start PCM stream";
            total = 0;
        }
    } else out.reserve(static_cast<size_t>(total) * 2);
    while (total > 0) {
        UINT32 frames = total > kBufFrames ? kBufFrames : total;
        std::memset(buf.data(), 0, buf.size());
        player.Render(frames * 4, buf.data());  // 4 bytes = 2ch × 16bit
        if (stream) {
            if (std::fwrite(buf.data(), 4, frames, stream) != frames) {
                if (err) *err = "PCM receiver disconnected";
                break;
            }
        } else {
            const int16_t* s = reinterpret_cast<const int16_t*>(buf.data());
            out.insert(out.end(), s, s + static_cast<size_t>(frames) * 2);
        }
        total -= frames;
    }

    player.Stop();
    player.UnloadFile();
    player.UnregisterAllPlayers();
    DataLoader_Deinit(loader);
    return out;
}

bool WriteWav16Stereo(const std::string& path, const std::vector<int16_t>& pcm,
                      int sample_rate) {
    FILE* f = utf8::Fopen(path, "wb");
    if (!f) return false;
    const uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * 2);
    const uint32_t riff = 36 + data_bytes;
    auto put32 = [&](uint32_t v) {
        uint8_t b[4] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8),
                        static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 24)};
        std::fwrite(b, 1, 4, f);
    };
    auto put16 = [&](uint16_t v) {
        uint8_t b[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)};
        std::fwrite(b, 1, 2, f);
    };
    std::fwrite("RIFF", 1, 4, f);
    put32(riff);
    std::fwrite("WAVEfmt ", 1, 8, f);
    put32(16);
    put16(1);                       // PCM
    put16(2);                       // 2ch
    put32(static_cast<uint32_t>(sample_rate));
    put32(static_cast<uint32_t>(sample_rate * 4));
    put16(4);                       // block align
    put16(16);                      // bits
    std::fwrite("data", 1, 4, f);
    put32(data_bytes);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
    return true;
}

}  // namespace speech
