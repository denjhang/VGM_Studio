// CsmChip.h —— CSM 语音在 YM2151 / YM2203 / YM3812 上的共用数学。
//
// 三个芯片做 CSM 语音的寄存器完全不同（csm2203.cpp 与 txt2vgm.cpp 都要用），
// 所以把"频率 ↔ 寄存器值"这部分抽到这里，一处定义两处用：
//
//   YM2151 (OPM)：KC 半音网格，8 个通道各一条正弦，噪声走 ch7
//   YM2203 (OPN)：ch3 特殊模式，4 个算子各一条正弦（**只有 4 条**）
//   YM3812 (OPL)：全片 9 通道 CSM，每通道载波一条正弦（最多 9 条）
//
// 每条路径的寄存器约束见 docs/CSM-OPN-OPL.md。这里只有纯函数，没有状态。

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace csmchip {

// 把共振峰吸附到最近的 F0 整数倍。
// CSM 的相位清零把波形强行变成 F0 周期 ⇒ 谱能量只能落在 F0 的谐波上。
// 共振峰不在谐波上时会漏到相邻谐波（实测旁瓣只压到 −22 dB，吸附后 −49 dB）。
double SnapToHarmonic(double hz, double f0) {
    if (f0 < 1.0) return hz;
    return std::max(1.0, std::round(hz / f0)) * f0;
}

// ── YM2203 (OPN) ─────────────────────────────────────────────────────────
// ch3 特殊模式：4 个算子各拿一个 11 位 blk/fnum。
//
// ★ 算子与参数寄存器的对应不是 0,1,2,3 而是 1,0,2,3：
//   fmopn.c:2387-2390 把 fc[1],fc[2],fc[0],ch.fc 依次映射到 SLOT1..SLOT4，
//   而 SLOT1..4 的索引是 0,2,1,3；两次置换叠起来的结果就是这个顺序。
constexpr int kOpnSlotOrder[4] = {1, 0, 2, 3};
// 频率寄存器：先高字节（暂存 block），必须紧接低字节（实测：中间插别的通道
// 的频率写会把暂存改掉）。寄存器低 2 位 = 通道号，ch3 → 2。
constexpr uint8_t kOpnFnHi[4] = {0xAC, 0xAD, 0xAE, 0xA6};
constexpr uint8_t kOpnFnLo[4] = {0xA8, 0xA9, 0xAA, 0xA2};

// 第 fm 个共振峰对应的参数寄存器基址（0x00=DT/MUL, 0x10=TL, 0x20=KS/AR, …）
inline uint8_t OpnParamBase(int fm) {
    return static_cast<uint8_t>(0x30 + kOpnSlotOrder[fm & 3] * 4 + 2);
}

// f = rate * (((fnum*32*64) >> (7-block)) * MUL >> 1) / 2^24，rate = clock/72
inline double OpnPhaseHz(int blk, int fnum, uint32_t clock, int mul) {
    const int64_t incr = (((static_cast<int64_t>(fnum) * 32 * 64) >> (7 - blk)) * mul) >> 1;
    return (clock / 72.0) * static_cast<double>(incr) / (1 << 24);
}

// ★ 不能"从 blk=0 往上扫、遇到 f<=hz 就返回"：blk=0 的最大频率只有 ~54 Hz，
//   任何目标都会在 fnum=2047 处立即满足，结果所有共振峰都落到 54 Hz。
//   正确做法：先跳过最大频率仍不够的 block，再在能覆盖的 block 里二分。
inline bool OpnFnum(double hz, uint32_t clock, int mul, int* blk_out, int* fnum_out) {
    for (int blk = 7; blk >= 0; blk--) {
        if (OpnPhaseHz(blk, 0, clock, mul) > hz) continue;
        int lo = 0, hi = 2047, best = -1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            if (OpnPhaseHz(blk, mid, clock, mul) <= hz) {
                best = mid;
                lo = mid + 1;
            } else {
                hi = mid - 1;
            }
        }
        if (best >= 0) {
            *blk_out = blk;
            *fnum_out = best;
            return true;
        }
    }
    return false;
}

// Timer A 周期 = 72*(1024-TA)/clock（预分频 72 = opn_pres[2]*1，YM2203 复位值）
inline int OpnTaFor(double f0, uint32_t clock) {
    if (f0 <= 0) f0 = 100.0;
    const int ta = static_cast<int>(std::lround(1024.0 - (clock / 72.0) / f0));
    return std::max(0, std::min(1023, ta));
}
inline double OpnPeriodSec(int ta, uint32_t clock) {
    return 72.0 * (1024 - ta) / clock;
}

// ── YM3812 (OPL) ─────────────────────────────────────────────────────────
// 算子寄存器偏移不是线性：ch0..2 → 0x00..0x02，ch3..5 → 0x08..0x0A，
// ch6..8 → 0x10..0x12；载波 = 调制器偏移 + 3。
inline int OplOff(int ch, int op) { return (ch / 3) * 8 + (ch % 3) + op * 3; }

// f = (clock/72) * fnum * 2^block / 2^20
inline bool OplFnum(double hz, uint32_t clock, int* blk_out, int* fnum_out) {
    const double rate = clock / 72.0;
    for (int blk = 0; blk < 8; blk++) {
        const int fnum = static_cast<int>(std::lround(hz * (1 << 20) / (rate * (1 << blk))));
        if (fnum >= 0 && fnum <= 1023) {
            *blk_out = blk;
            *fnum_out = fnum;
            return true;
        }
    }
    return false;
}

// Timer A 周期 = 288*(256-NA)/clock（= 4*(256-NA) 个芯片采样 @ clock/72）
inline int OplNaFor(double f0, uint32_t clock) {
    if (f0 <= 0) f0 = 100.0;
    const int na = static_cast<int>(std::lround(256.0 - (clock / 288.0) / f0));
    return std::max(0, std::min(255, na));
}
inline double OplPeriodSec(int na, uint32_t clock) { return 288.0 * (256 - na) / clock; }

// 把频率写成 OPL 的 10 位 fnum + 3 位 block 打包值（CSV 溯源用）
inline uint8_t OplPack(int blk, int fnum) {
    return static_cast<uint8_t>((blk << 2) | ((fnum >> 8) & 3));
}

// ── YMF262 (OPL3) ────────────────────────────────────────────────────────
// ★ OPL3 **没有硬件 CSM**（0x08 bit7 是死位，实测见 docs/CHIP-OPL-CSM.md §8），
//   所以这条路径改用软件重触发：每 1/F0 秒 key-off → key-on 一次，靠
//   `start_attack()` 里的 `m_phase = 0`（ymfm_fm.ipp:577）得到同样的硬同步。
//
// 18 通道分两个 bank（0..8 = port 0，9..17 = port 1）。bank 内算子布局与 OPL2
// 完全相同（3 组 × 2 算子），载波 = 调制器偏移 + 3。
inline int Opl3Bank(int ch) { return ch / 9; }
inline int Opl3Idx(int ch) { return ch % 9; }
inline int Opl3OpOff(int ch, int op) {
    const int i = Opl3Idx(ch);
    return (i / 3) * 8 + (i % 3) + op * 3;
}

// 原生采样率 = clock/288（预分频 8 × 36 算子），正好是 OPL2（clock/72）的 4 倍。
// 频率公式与 OPL2 同形，只是除数变成 288：
//   f = (clock/288) * fnum * 2^block / 2^20
inline double Opl3PhaseHz(int blk, int fnum, uint32_t clock) {
    return (clock / 288.0) * fnum * (1 << blk) / static_cast<double>(1 << 20);
}
inline bool Opl3Fnum(double hz, uint32_t clock, int* blk_out, int* fnum_out) {
    const double rate = clock / 288.0;
    for (int blk = 0; blk < 8; blk++) {
        const int fnum = static_cast<int>(std::lround(hz * (1 << 20) / (rate * (1 << blk))));
        if (fnum >= 0 && fnum <= 1023) {
            *blk_out = blk;
            *fnum_out = fnum;
            return true;
        }
    }
    return false;
}
// 单算子基础频率上限（block 7 / fnum 1023）≈ 6.2 kHz @ 14.3 MHz
inline double Opl3CeilingHz(uint32_t clock) { return Opl3PhaseHz(7, 1023, clock); }

// YM2203 的打包值（block 5 位 + fnum 高 3 位）
inline uint8_t OpnPack(int blk, int fnum) {
    return static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7));
}

}  // namespace csmchip