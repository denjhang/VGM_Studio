// VgmRender.h —— 把内存里的 VGM 渲染成 16bit 立体声 PCM（进程内，不 fork vgm2wav）。
//
// 用的是 libvgm 自己的播放链路：VGMPlayer 解析命令 → 芯片核合成 → PlayerA 混音。
// 与 `refs/libvgm/build/bin/vgm2wav.exe` 的输出是同一条路径（同一个 VGMPlayer +
// 同一个 YM2151 核），所以 `--check` 的判据与 wav2wav 出的 WAV 完全一致。
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace speech {

// 返回 16bit 交错立体声 PCM。失败返回空并写 err。
std::vector<int16_t> RenderVgm(const std::vector<uint8_t>& vgm, int sample_rate,
                               std::string* err, uint32_t muteMask = 0, FILE* stream = nullptr);

// 把 PCM 写成 16bit 立体声 WAV 文件
bool WriteWav16Stereo(const std::string& path, const std::vector<int16_t>& pcm, int sample_rate);

}  // namespace speech
