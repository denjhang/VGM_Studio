// YmfmRender —— 用 ymfm 把 VGM 里的 YM2151 / YM2203 / YM3812 写序列渲染成 16bit 立体声 PCM。
//
// 为什么需要这条路径（libvgm 不够用）：
//   * libvgm 的 `fmopl.c` **不驱动 OPL 定时器**（`T[0]` 只被赋值、从不递减，
//     `ym3812_timer_over` 无人调用）⇒ OPL2 的 CSM 在 libvgm 里永远不触发，
//     回放恒为 −180 dBFS。`docs/CSM-OPN-OPL.md` §3.2 有逐行证据。
//   * ymfm 实现了完整链路（`ymfm_set_timer` → `engine_timer_expired` →
//     `keyonoff(KEYON_CSM)`，见 `ymfm_fm.ipp:1541-1556`），三颗芯片都支持：
//     OPM `CSM_TRIGGER_MASK = ALL_CHANNELS`（8 通道）、OPN `= 1<<2`（只 ch3）、
//     OPL `= ALL_CHANNELS`（9 通道）。
//   * YM2151 / YM2203 两条路都能走；走 ymfm 是为了让同一个工具能出全部三颗 ——
//     播放器不一致时，至少还有一条自己可复现的渲染路径。
//
// ★ 两个单位陷阱（踩过，见 docs/CSM-OPN-OPL.md §5）：
//   1. `generate(1)` 前进一个**芯片原生采样**，不是 44100：OPM = clock/64、
//      OPL2 = clock/72、YM2203 @ MAX fidelity = clock/4。VGM 的等待按 44100 计，必须换算。
//   2. `ymfm_set_timer()` 的单位是**主时钟周期**，一次 `generate(1)` 前进
//      `clock / sample_rate(clock)` 个主时钟（OPM 64、OPL2 72、YM2203 4）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace speech {

// 返回 16bit 交错立体声 PCM（sample_rate 为输出采样率，内部从芯片原生率降采样）。
// 支持含 YM2151(0x54) / YM2203(0x55) / YM3812(0x5A) 写命令的单芯片 VGM。
std::vector<int16_t> RenderVgmYmfm(const std::vector<uint8_t>& vgm, int sample_rate,
                                   std::string* err);

// 从 VGM 头部认芯片，返回可打印的名字（"YM2151" / "YM2203" / "YM3812"），
// 认不出返回空串。供 vgm2wav 这类命令行工具先校验再渲染。
std::string DetectVgmChip(const std::vector<uint8_t>& vgm);

}  // namespace speech