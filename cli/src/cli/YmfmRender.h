// YmfmRender —— 用 ymfm 把 VGM 里的 YM2203 / YM3812 写序列渲染成 16bit 立体声 PCM。
//
// 为什么需要这条路径（libvgm 两条都不够用）：
//   * libvgm 的 `fmopl.c` **不驱动 OPL 定时器**（`T[0]` 只被赋值、从不递减，
//     `ym3812_timer_over` 无人调用）⇒ OPL2 的 CSM 在 libvgm 里永远不触发，
//     回放恒为 −180 dBFS。`docs/CSM-OPN-OPL.md` §3.2 有逐行证据。
//   * ymfm 实现了完整链路（`ymfm_set_timer` → `engine_timer_expired` →
//     `keyonoff(KEYON_CSM)`），是唯一能在进程内验证 / 渲染 OPL CSM 的路径。
//   * YM2203 两条路都能走；这里也支持，用于和 libvgm 的 fmopn.c 做交叉验证。
//
// ★ 两个单位陷阱（踩过，见 docs/CSM-OPN-OPL.md §5）：
//   1. `generate(1)` 前进一个**芯片原生采样**：OPL2 = clock/(4*18) = clock/72 ≈ 49.7 kHz，
//      YM2203 @ MAX fidelity = clock/4 ≈ 1 MHz。VGM 的等待按 44100 计，必须换算。
//   2. `ymfm_set_timer()` 的单位是**主时钟周期**，一次 `generate(1)` 前进
//      `clock / sample_rate(clock)` 个主时钟（OPL2 = 72，YM2203 = 4）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace speech {

// 返回 16bit 交错立体声 PCM（sample_rate 为输出采样率，内部从芯片原生率降采样）。
// 只支持含 YM2203(0x55) 或 YM3812(0x5A) 写命令的 VGM；其他芯片返回空并写 err。
std::vector<int16_t> RenderVgmYmfm(const std::vector<uint8_t>& vgm, int sample_rate,
                                   std::string* err);

}  // namespace speech