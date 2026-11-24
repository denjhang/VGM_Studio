// txt2vgm —— 文本 → YM2151 CSM 语音 VGM（中/英/日，声音角色可配置）。
//
// ★ 完整的进程内语音合成：文本进、VGM 出。不 fork espeak-ng.exe，不写临时 .bat。
//   文本 → 音素串 / 停顿时长 / 语调类型由链进来的 libespeak-ng 直接给出
//   （espeak_phonemize.h）；`--wav` 的试听 WAV 由 libvgm 在内存里渲染
//   （VgmRender.h）；`--check` 复用 SpeechCheck.cpp（与 wavcheck 同一份判据）。
//
// 数据来源：
//   * 音素串/停顿/语调：espeak_TextToPhonemesWithTerminator()
//   * 共振峰与 WAV  ：espeak-ng-data/{phontab,phonindex,phondata}，见 espeak_data.h
//   * 声调          ：cmn 的 Tone(p1,p2,...) 编译进 PHONEME_TAB 的 start_type/end_type
//   * 声音角色      ：espeak 的 voice 文件（lang/* 与 voices/!v/*），见 espeak_voice.h
//                     —— pitch / formant / stressAmp / intonation / tunes 全部照读
//
// 映射规则（由 docs/CX5M-CSM-ENGINE-CHOICE.md 的实测预算决定）：
//   * F1..F4 → ch0..ch3 的 KC；KC 只有半音网格，每个共振峰取最近的合法 KC
//   * 共振峰幅度 fheight(0..255) → TL（0.7526 dB/单位）
//   * F0 由音素内的音高轮廓决定；Timer A index = 1024 − clock/(64·F0)
//   * 清擦音 → ch7 噪声发生器（0x0F bit7 + 低 5 位周期），幅度用帧 rms → TL
//   * 一条 CSM 记录 = 一个 F0 周期，所以时间分辨率随 F0 变（芯片事实）
//
// 用法（完整说明见 docs/TXT2VGM.md）：
//   txt2vgm --data refs/espeak-ng/build/espeak-ng-data --voice cmn \
//           --text "你好世界" -o out/a.vgm
//   txt2vgm --data ... --voice en+f3 --text "hello" --speed 200 --wordgap 2 \
//           -o out/b.vgm --wav --check
//   txt2vgm --data ... --txt notes.txt --voice cmn -o out/c.vgm
//   txt2vgm --list-voices
//
// 同时写同名 .csv（每条 CSM 记录的应然寄存器值），格式与 csm2vgm 一致。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

#include "CsmChip.h"
#include "SpeechCheck.h"
#include "Utf8Path.h"
#include "VgmRender.h"
#include "YmfmRender.h"
#include "espeak_data.h"
#include "espeak_phonemize.h"
#include "espeak_voice.h"

namespace {

// ★ Windows 上 main 的 argv 是 **ANSI 代码页**，从 bash 传进来的 UTF-8 中文/日文
//   会被拆坏（表现为 espeak 拿它当乱码英文读，输出 `_:(en),oU_|…` 这种）。
//   所以改用 GetCommandLineW + CommandLineToArgvW 取宽字符，再转 UTF-8。
std::vector<std::string> Utf8Args(int argc, char** argv) {
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv && wargc > 0) {
        std::vector<std::string> out;
        out.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; i++) {
            int need = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(need > 0 ? need - 1 : 0), '\0');
            if (need > 0)
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, &s[0], need, nullptr, nullptr);
            out.push_back(std::move(s));
        }
        LocalFree(wargv);
        return out;
    }
    (void)argc;
    (void)argv;
#else
    (void)argc;
    (void)argv;
#endif
    std::vector<std::string> out;
    for (int i = 0; i < argc; i++) out.emplace_back(argv[i]);
    return out;
}

const uint32_t kChipClock = 3579545;
const uint32_t kSampleRate = 44100;

// ── VGM 写出（与 csm2vgm 同一套）──────────────────────────────────────────
// 三种芯片的寄存器写命令字与 VGM 头里的时钟字段：
//   YM2151 → 0x54，clock @ 0x30
//   YM2203 → 0x55，clock @ 0x44
//   YM3812 → 0x5A，clock @ 0x50
//   YMF262 → 0x5E（port 0）/ 0x5F（port 1），clock @ 0x5C，要求 VGM ≥ 1.51
enum class Chip { kOpm, kOpn, kOpl, kOpl3 };

constexpr uint32_t kOpnClock = 3993600;    // YM2203（PC-88/98 与多数声卡）
constexpr uint32_t kOplClock = 3579545;    // YM3812
constexpr uint32_t kOpl3Clock = 14318180;  // YMF262（Sound Blaster 16 / AdLib Gold）

class VgmWriter {
public:
    explicit VgmWriter(Chip chip = Chip::kOpm, uint32_t clock = kChipClock)
        : chip_(chip), clock_(clock) {}

    void Reg(uint8_t r, uint8_t v) { Reg16(r, v); }

    // ★ OPL3 有 18 个通道，寄存器地址跨到 0x100+（bank 1 走 port 1 = 0x5F）。
    //   其余芯片的寄存器都是 8 位，这条重载只为 OPL3 存在。
    void Reg16(uint16_t r, uint8_t v) {
        if (chip_ == Chip::kOpl3 && r >= 0x100) {
            data_.push_back(0x5F);
            data_.push_back(static_cast<uint8_t>(r & 0xFF));
            data_.push_back(v);
            return;
        }
        switch (chip_) {
            case Chip::kOpm: data_.push_back(0x54); break;
            case Chip::kOpn: data_.push_back(0x55); break;
            case Chip::kOpl: data_.push_back(0x5A); break;
            case Chip::kOpl3: data_.push_back(0x5E); break;
        }
        data_.push_back(static_cast<uint8_t>(r & 0xFF));
        data_.push_back(v);
    }
    // 算子级寄存器（0x20/0x40/0x60/0x80/0xE0 基址）。OPL 的算子偏移不是线性的
    // （3 组 × 2 算子），OPL3 的 bank 1 还要再加 0x100。
    void RegOp(int ch, int op, uint8_t base, uint8_t v) {
        if (chip_ != Chip::kOpl3) {
            Reg(static_cast<uint8_t>(base + csmchip::OplOff(ch, op)), v);
            return;
        }
        Reg16(static_cast<uint16_t>(base + csmchip::Opl3OpOff(ch, op) +
                                    0x100 * csmchip::Opl3Bank(ch)),
              v);
    }
    // 通道级寄存器（0xA0/0xB0/0xC0 基址）：OPL3 的 bank 1 要加 0x100，走 port 1。
    void RegCh(int ch, uint8_t base, uint8_t v) {
        if (chip_ != Chip::kOpl3) {
            Reg(static_cast<uint8_t>(base + ch), v);
            return;
        }
        Reg16(static_cast<uint16_t>(base + csmchip::Opl3Idx(ch) +
                                    0x100 * csmchip::Opl3Bank(ch)),
              v);
    }

    void Wait(uint32_t n) {
        while (n > 0) {
            if (n <= 16) {
                data_.push_back(static_cast<uint8_t>(0x70 + (n - 1)));
                samples_ += n;
                n = 0;
            } else {
                uint32_t step = n > 0xFFFF ? 0xFFFF : n;
                data_.push_back(0x61);
                data_.push_back(static_cast<uint8_t>(step & 0xFF));
                data_.push_back(static_cast<uint8_t>((step >> 8) & 0xFF));
                samples_ += step;
                n -= step;
            }
        }
    }
    uint32_t samples() const { return samples_; }

    std::vector<uint8_t> Finish() {
        data_.push_back(0x66);
        std::vector<uint8_t> out(0x80, 0);
        std::memcpy(out.data(), "Vgm ", 4);
        PutLE32(&out, 0x04, static_cast<uint32_t>(0x80 - 4 + data_.size()));
        // YMF262 的命令是 VGM 1.51 才加的；其余三颗 1.50 就够。
        PutLE32(&out, 0x08, chip_ == Chip::kOpl3 ? 0x151 : 0x150);
        PutLE32(&out, 0x18, samples_);
        PutLE32(&out, 0x24, 60);
        switch (chip_) {
            case Chip::kOpm: PutLE32(&out, 0x30, clock_); break;
            case Chip::kOpn: PutLE32(&out, 0x44, clock_); break;
            case Chip::kOpl: PutLE32(&out, 0x50, clock_); break;
            case Chip::kOpl3:
                PutLE32(&out, 0x5C, clock_);   // YMF262 clock
                break;
        }
        PutLE32(&out, 0x34, 0x80 - 0x34);
        out.insert(out.end(), data_.begin(), data_.end());
        return out;
    }

private:
    static void PutLE32(std::vector<uint8_t>* b, size_t ofs, uint32_t v) {
        (*b)[ofs + 0] = static_cast<uint8_t>(v);
        (*b)[ofs + 1] = static_cast<uint8_t>(v >> 8);
        (*b)[ofs + 2] = static_cast<uint8_t>(v >> 16);
        (*b)[ofs + 3] = static_cast<uint8_t>(v >> 24);
    }
    std::vector<uint8_t> data_;
    uint32_t samples_ = 0;
    Chip chip_ = Chip::kOpm;
    uint32_t clock_ = kChipClock;
};

// ── 频率 ↔ KC ────────────────────────────────────────────────────────────
// KC 低四位是 12 个合法音名码，从 **C#** 起步（实测 0x4A = 440 Hz），
// 见 docs/CHIP-YM2151.md §2.2 与 CX5M-CSM-VGM-OUTPUT.md §2.1。
const int kNoteCode[12] = {0x00, 0x01, 0x02, 0x04, 0x05, 0x06,
                           0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E};

double KcToHz(uint8_t kc) {
    const int oct = (kc >> 4) & 7;
    const int code = kc & 0x0F;
    for (int i = 0; i < 12; i++) {
        if (kNoteCode[i] != code) continue;
        const int abs_semi = oct * 12 + i + 1;  // 0x0E 是"下一八度的 C"
        return 261.6255653 * std::pow(2.0, (abs_semi - 48) / 12.0);
    }
    return 0.0;
}

uint8_t HzToKc(double hz) {
    uint8_t best = 0x40;
    double best_d = 1e18;
    for (int oct = 0; oct <= 7; oct++) {
        for (int i = 0; i < 12; i++) {
            uint8_t kc = static_cast<uint8_t>((oct << 4) | kNoteCode[i]);
            double f = KcToHz(kc);
            if (f <= 0) continue;
            double d = std::fabs(std::log(f / hz));
            if (d < best_d) {
                best_d = d;
                best = kc;
            }
        }
    }
    return best;
}

// ── 幅度 → TL ────────────────────────────────────────────────────────────
// TL 每单位 0.7526 dB（docs/volume-scale-4to1.md）。h=255 是全幅参考。
uint8_t HeightToTl(int h, int gain) {
    if (h <= 0) return 127;
    double db = -20.0 * std::log10(std::max(1, h) / 255.0);
    int tl = gain + static_cast<int>(std::lround(db / 0.7526));
    return static_cast<uint8_t>(std::clamp(tl, 0, 127));
}

uint32_t PeriodSamples(double f0) {
    if (f0 <= 0) f0 = 100.0;
    double sec = 1.0 / f0;
    return static_cast<uint32_t>(std::max(1.0, std::round(sec * kSampleRate)));
}

// YM2151 的 Timer A index（1024 − clock/(64·F0)）。OPN/OPL 另有两个公式，
// 见 CsmChip.h 的 OpnTaFor / OplNaFor。
uint16_t TimerAIndex(double f0) {
    if (f0 <= 0) f0 = 100.0;
    double idx = 1024.0 - static_cast<double>(kChipClock) / (64.0 * f0);
    int v = static_cast<int>(std::lround(idx));
    return static_cast<uint16_t>(std::clamp(v, 0, 1023));
}

// ── 按芯片分派的寄存器写出 ───────────────────────────────────────────────
// 三种芯片的 CSM 语音写的是完全不同的寄存器组，但语义一致：
//   "每 1/F0 秒设一次 Timer A，再写 N 路载波频率 + N 路 TL"。
// 这三个函数就是那个共同语义，OPM 分支与历史产物逐字节一致。

// Timer A 与"一条记录结束"标志。
// OPM：0x10/0x11（0x11 的 bit7 是音素末条标志，芯片靠它做应答）
// OPN：0x24/0x25（load 位不重装，见 docs/CSM-OPN-OPL.md §1.4）
// OPL：0x02（0x04 的启动位只在开头置一次）
// OPL3：**没有 Timer A 可用**（0x08 bit7 是死位），周期起点改由软件 key-off→key-on
//       制造（见 EmitOpl3Cycle），所以这里什么都不写。
void EmitTimerA(VgmWriter* v, Chip chip, uint32_t clock, double f0, bool end_flag,
                int* opl_last_na) {
    switch (chip) {
        case Chip::kOpm: {
            const uint16_t idx = TimerAIndex(f0);
            v->Reg(0x10, static_cast<uint8_t>((idx >> 2) & 0xFF));
            v->Reg(0x11, static_cast<uint8_t>((idx & 3) | (end_flag ? 0x80 : 0)));
            break;
        }
        case Chip::kOpn: {
            // ★ YM2203 的 TimerAOver 每次都从 ST->TA 重读（fmopn.c:1029
            //   `ST->TAC = (1024-ST->TA)`），所以中途改 0x24/0x25 直接生效，
            //   不需要动 0x27 的 load 位（那位只在 0→1 的那一刻装载）。
            const int ta = csmchip::OpnTaFor(f0, clock);
            v->Reg(0x24, static_cast<uint8_t>((ta >> 2) & 0xFF));
            v->Reg(0x25, static_cast<uint8_t>(ta & 0x03));
            break;
        }
        case Chip::kOpl: {
            // ★ OPL 不一样：ymfm 只在写 **0x04**（REG_MODE）时调 update_timer，
            //   而且 update_timer 只在 timer 未运行时才装载新周期。所以"换周期"
            //   必须是 停（bit0=0）→ 启（bit0=1）两步，光写 0x02 无效。
            // ★ OPL 的 Timer A 必须**每记录重装**（ymfm 只在写 0x04 时算周期），
            //   而且周期要**比这条记录短一点点**：两者一旦精确相等（F0 = 110 Hz
            //   时 288*(256-NA)/clock 恰好等于 447.3 个 VGM 采样），下一条记录的
            //   "停表"会正好落在本该溢出的那个采样上，把那次溢出取消掉 ——
            //   实测全曲一次都不触发、整段静音。
            //   这里把周期压到 ~99%（NA + 1 ⇒ 36000 clocks ⇒ 443.4 采样），
            //   溢出点稳定落在记录内。音高偏差 < 1%，在 CSM 里听不出来。
            const int na = std::min(255, csmchip::OplNaFor(f0, clock) + 1);
            v->Reg(0x02, static_cast<uint8_t>(na & 0xFF));
            v->Reg(0x04, 0x40);                     // bit7=0, bit0=0：停表（等待重装）
            v->Reg(0x04, 0x40 | 0x01);              // bit7=0, bit0=1：按新周期重装并启动
            *opl_last_na = na;   // 仅用于调试跟踪
            break;
        }
        case Chip::kOpl3:
            // 软件重触发：周期由 EmitOpl3Cycle 的 key-off/key-on 制造，无寄存器要写。
            break;
    }
}

// N 路载波：hz[] 是共振峰频率，tl[] 是幅度（127 = 静音）。
// silent = true 时只把 N 路 TL 拉满（停顿段用）。
void EmitCarriers(VgmWriter* v, Chip chip, uint32_t clock, const double* hz, const int* tl,
                  const uint8_t* kc, int n, bool silent) {
    switch (chip) {
        case Chip::kOpm: {
            if (!silent) for (int z = 0; z < n; z++) v->Reg(static_cast<uint8_t>(0x28 + z), kc[z]);
            for (int z = 0; z < n; z++)
                v->Reg(static_cast<uint8_t>(0x60 + z),
                       static_cast<uint8_t>(silent ? 127 : tl[z]));
            // ★ 静音段也写 0x14：历史产物（v1/v2/v3）就是这么发的，
            //   为了让 YM2151 路径逐字节不变，这里保持原样。
            v->Reg(0x14, 0x9F);   // 应答 Timer A
            break;
        }
        case Chip::kOpn: {
            // ★ 只有 4 路：ch3 特殊模式的 4 个算子。频率寄存器必须"高字节紧接低字节"。
            for (int z = 0; z < n && z < 4; z++) {
                if (silent) {
                    v->Reg(static_cast<uint8_t>(csmchip::OpnParamBase(z) + 0x10), 0x7F);
                    continue;
                }
                int blk = 0, fnum = 0;
                const double h = (tl[z] >= 127 || hz[z] <= 0.0) ? 0.0 : hz[z];
                if (h > 0.0 && csmchip::OpnFnum(h, clock, 1, &blk, &fnum)) {
                    v->Reg(csmchip::kOpnFnHi[z], csmchip::OpnPack(blk, fnum));
                    v->Reg(csmchip::kOpnFnLo[z], static_cast<uint8_t>(fnum & 0xFF));
                }
                v->Reg(static_cast<uint8_t>(csmchip::OpnParamBase(z) + 0x10),
                       static_cast<uint8_t>(tl[z]));
            }
            break;
        }
        case Chip::kOpl: {
            for (int z = 0; z < n && z < 9; z++) {
                if (silent) {
                    v->Reg(static_cast<uint8_t>(0x40 + csmchip::OplOff(z, 1)), 0x3F);
                    continue;
                }
                // ★ CSV 的 TL 列统一用 OPM 口径（0..127，127 = 静音），到寄存器
                //   这一步才折算成 OPL 的 6 位（0..63）。
                //   OPL 的 TL 只有 47 dB 行程（OPM 是 96 dB），直接截断会让轻辅音
                //   全部撞到 0x3F = 静音（实测 /h/ 整段 −240 dBFS）。所以按比例压缩
                //   到 6 位：127（静音）→63，0（最响）→0。
                //   **不能** `& 0x3F`：OPM 的 73 与成 6 位会变 9（反而更响）。
                if (tl[z] >= 127 || hz[z] <= 0.0) {
                    v->Reg(static_cast<uint8_t>(0x40 + csmchip::OplOff(z, 1)), 0x3F);
                    continue;
                }
                // OPL 的 TL 只有 47 dB 行程（OPM 有 96 dB，见 volume-scale-4to1.md）。
                int blk = 0, fnum = 0;
                if (csmchip::OplFnum(hz[z], clock, &blk, &fnum)) {
                    v->Reg(static_cast<uint8_t>(0xA0 + z), static_cast<uint8_t>(fnum & 0xFF));
                    v->Reg(static_cast<uint8_t>(0xB0 + z), csmchip::OplPack(blk, fnum));
                }
                v->Reg(static_cast<uint8_t>(0x40 + csmchip::OplOff(z, 1)),
                       static_cast<uint8_t>(std::lround(tl[z] * 63.0 / 127.0)));
            }
            break;
        }
        case Chip::kOpl3: {
            // 只写频率与 TL，**不写 key 位** —— key 由调用方在 EmitOpl3Cycle 里
            // 按"关 → 等 2 个采样 → 开"的顺序单独发（那是软件 CSM 的相位清零点）。
            for (int z = 0; z < n && z < 9; z++) {
                const int idx = csmchip::Opl3Idx(z);
                if (silent || tl[z] >= 127 || hz[z] <= 0.0) {
                    v->RegOp(z, 1, 0x40, 0x3F);
                    continue;
                }
                int blk = 0, fnum = 0;
                if (csmchip::Opl3Fnum(hz[z], clock, &blk, &fnum)) {
                    v->RegCh(idx, 0xA0, static_cast<uint8_t>(fnum & 0xFF));
                    v->RegCh(idx, 0xB0, csmchip::OplPack(blk, fnum));   // key 位 = 0
                }
                v->RegOp(z, 1, 0x40,
                         static_cast<uint8_t>(std::lround(tl[z] * 63.0 / 127.0)));
            }
            break;
        }
    }
}

// ── OPL3 的 BGM 轨（只为验证"语音 + 音乐共存"，默认关）───────────────────
// ★ 这条轨存在的意义就是**证据**：软件 CSM 是逐通道的，所以 ch0..3 说话时
//   bank 1 的 ch9..11 可以是完全独立的普通 FM 音符。OPN 靠 ch3 特殊模式做到
//   同样的事；OPL2 做不到（硬件 CSM 是整片触发）。
struct Music {
    bool on = false;
    bool started = false;
    uint32_t next_at = 0;   // 下一个音符的绝对采样位置
    int step = 0;           // 第几个音（音阶表下标会取模）
    int8_t note_bit = 0;    // 当前是否按着
};

// 五声音阶（A3 C4 D4 E4 G4），0.28 秒一个音
inline const double* MusicScale() {
    static const double hz[5] = {220.0, 261.6256, 293.6648, 329.6276, 391.9954};
    return hz;
}
constexpr uint32_t kMusicStep = 12348;   // 0.28 s @ 44100

// 发一个音乐音符：key-off → 等 1 个采样 → 写频率 → key-on。
// 那个 1 采样与语音重触发同理（同一采样内 off/on 是净 on，不会重新起音）。
void MusicEmit(VgmWriter* v, Music* m) {
    const double hz = MusicScale()[m->step % 5];
    int blk = 0, fnum = 0;
    if (!csmchip::Opl3Fnum(hz, kOpl3Clock, &blk, &fnum)) return;
    const uint8_t pack = csmchip::OplPack(blk, fnum);
    v->RegCh(9, 0xB0, pack);     // key off
    v->Wait(1);
    v->RegCh(9, 0xA0, static_cast<uint8_t>(fnum & 0xFF));
    v->RegCh(9, 0xB0, static_cast<uint8_t>(pack | 0x20));   // key on
    m->step++;
}

// 把 n 个采样拆开，在每个音符的起点插入寄存器写。
void WaitWithMusic(VgmWriter* v, Music* m, uint32_t n) {
    uint32_t done = 0;
    while (done < n) {
        uint32_t step = n - done;
        if (m->next_at > v->samples()) step = std::min(step, m->next_at - v->samples());
        if (step > 0) {
            v->Wait(step);
            done += step;
        }
        while (m->next_at <= v->samples()) {
            MusicEmit(v, m);
            m->next_at += kMusicStep;
        }
    }
}

// OPL3 的"一个 CSM 周期"：key-off → 等 → key-on。
//
// ★ 为什么必须有那 2 个采样的间隔：ymfm 的 keyonoff 只给 m_keyon_live 置位，
//   真正的 clock_keystate()（以及 start_attack 里的 m_phase = 0）在每个**原生
//   采样**的 prepare() 里跑。off 与 on 落在同一个采样内就是净 ON ⇒ 相位不清零
//   ⇒ 完全没有硬同步（实测栅格能量反而低 24 dB）。
//   实测 gap=1/2/4 效果一样（栅格/原频比 +31.7/+31.9/+31.9 dB），取 2 个 44100
//   采样（≈2.26 个原生采样）最稳。
//
// ★ 静音记录（TL 全 127）不能只靠 TL：OPL 的 TL 只有 47 dB 行程，0x3F 实测仍有
//   −47 dBFS，而 RR=0 意味着 key-off 之后包络**永不衰减** ⇒ 停顿时从 −47 直上
//   −39.5（两个并联算子叠加）。真正的静音只有一条路：把 0xC0 的 bit4 清掉
//   （NEW 模式下 `ch_output_0()==0` ⇒ add_to_output 直接跳过，是数字静音）。
void EmitOpl3Cycle(VgmWriter* v, int n, const uint8_t* kc, bool silent, uint32_t per,
                   Music* music) {
    const uint8_t out_bits = silent ? 0x01 : 0x11;   // bit4 = 输出到 out0
    for (int z = 0; z < n && z < 9; z++) {
        const int idx = csmchip::Opl3Idx(z);
        v->RegCh(idx, 0xB0, kc[z]);        // key off（保留 block/fnum）
        v->RegCh(idx, 0xC0, out_bits);     // 输出总线开关
    }
    if (silent) {
        if (music) WaitWithMusic(v, music, per);
        else v->Wait(per);
        return;
    }
    if (music) WaitWithMusic(v, music, 2);
    else v->Wait(2);
    for (int z = 0; z < n && z < 9; z++) {
        v->RegCh(csmchip::Opl3Idx(z), 0xB0, static_cast<uint8_t>(kc[z] | 0x20));   // key on
    }
    const uint32_t rest = per > 2 ? per - 2 : per;
    if (music) WaitWithMusic(v, music, rest);
    else v->Wait(rest);
}

// 一个共振峰的"寄存器编码"：CSV 的 kc 列 + 该编码实际代表的频率。
//   OPM：KC 半音网格（从 C# 起步），实际频率 = KcToHz(kc)
//   OPN：11 位 blk/fnum，打包成 (blk<<3)|fnum 高 3 位
//   OPL：10 位 blk/fnum，打包成 (blk<<2)|fnum 高 2 位
struct CarrierCode {
    uint8_t reg = 0;
    double hz = 0.0;
    bool ok = false;
};

CarrierCode EncodeCarrier(Chip chip, uint32_t clock, double hz) {
    CarrierCode c;
    if (hz <= 0.0) return c;
    if (chip == Chip::kOpm) {
        c.reg = HzToKc(hz);
        c.hz = KcToHz(c.reg);
        c.ok = c.hz > 0.0;
        return c;
    }
    int blk = 0, fnum = 0;
    if (chip == Chip::kOpn) {
        if (!csmchip::OpnFnum(hz, clock, 1, &blk, &fnum)) return c;
        c.reg = csmchip::OpnPack(blk, fnum);
        c.hz = csmchip::OpnPhaseHz(blk, fnum, clock, 1);
    } else if (chip == Chip::kOpl3) {
        if (!csmchip::Opl3Fnum(hz, clock, &blk, &fnum)) return c;
        c.reg = csmchip::OplPack(blk, fnum);
        c.hz = csmchip::Opl3PhaseHz(blk, fnum, clock);
    } else {
        if (!csmchip::OplFnum(hz, clock, &blk, &fnum)) return c;
        c.reg = csmchip::OplPack(blk, fnum);
        c.hz = (clock / 72.0) * fnum * (1 << blk) / static_cast<double>(1 << 20);
    }
    c.ok = c.hz > 0.0;
    return c;
}

// 频谱天花板：OPM 的 KC 到 oct7 B ≈ 4190 Hz；OPN 的 11 位 fnum 能到 ~17 kHz；
// OPL 的 10 位 fnum 到 ~7.7 kHz。超出的峰一律**丢掉**（夹到上限会拍频）。
double ChipCeilingHz(Chip chip, uint32_t clock) {
    switch (chip) {
        case Chip::kOpm: return 4190.0;
        case Chip::kOpn: return 8000.0;   // 留余量，超了也没意义
        case Chip::kOpl: return 7000.0;
        case Chip::kOpl3: return 7000.0;
    }
    return 4190.0;
}

// OPM 的 ch7 噪声通道（0x0F 周期 + 0x7F TL）。只有 YM2151 有；另两个芯片是空操作。
void EmitNoisePeriod(VgmWriter* v, Chip chip, int period) {
    if (chip != Chip::kOpm) return;
    v->Reg(0x0F, static_cast<uint8_t>(0x80 | (period & 0x1F)));
}
void EmitNoiseOff(VgmWriter* v, Chip chip) {
    if (chip != Chip::kOpm) return;
    v->Reg(0x0F, 0x00);
    v->Reg(0x7F, 0x7F);
}
void EmitNoiseLevel(VgmWriter* v, Chip chip, uint8_t tl) {
    if (chip != Chip::kOpm) return;
    v->Reg(0x7F, tl);
}

// ── 音素串解析 ───────────────────────────────────────────────────────────
struct Token {
    int code = 0;
    std::string name;
    uint8_t type = 0;
    uint8_t start_type = 0;  // espeak 的 pitch 单位（0..255），Tone() 里的 min
    uint8_t end_type = 0;    // 同上，Tone() 里的 max
    uint8_t std_length = 0;  // PHONEME_TAB.std_length：停顿是 mS/2，元音也是
    uint8_t length_mod = 0;  // PHONEME_TAB.length_mod：查 length_mods 表的行/列
    int pause_ms = 0;        // >0 = 这是合成出来的"静音段"（标点引出的从句停顿）
    bool is_clause = false;  // 这是 `-x` 输出里的换行 = 从句边界（要补标点停顿）
    bool has_tone = false;
    std::string tone_name;   // 声调标记本身（"1"/"2"/"3"/"4"/"214"…）
    uint16_t tone_program = 0;  // 声调音素在 phonindex 里的程序（取它的 pitch 包络）
    int stress_level = 0;    // espeak 的 stresslevel：0 无标记 / 3 次重音(,) / 4 主重音(')
    bool newword = false;    // 该音素是词（中文里是"字"）的首音素
    bool tone_table = false; // 所在表是声调语言（cmn/yue/vi）
    int table = -1;          // 音素所在的表（可能来自 includes 链）
    int index_in_table = -1;
};

struct Seg {
    Token tok;
    double dur_ms = 0;
    double gap_ms = 0;       // 本段开始前的 prepause（静音），来自 espeak 的 prepause 表
    bool zero = false;       // 词边界（`_|`）：只参与语调/时长计算，不产生任何输出
    bool clause = false;     // 从句边界（`-x` 的换行）：插标点停顿
    std::vector<espk::Frame> frames;
    bool wav_only = false;   // espeak 里这条音素只有 WAV、没有共振峰帧
    double wav_dbfs = -60.0; // 该 WAV 按 espeak 的增益链换算出的峰值 dBFS（有 WAV 时有效）
    bool is_pause = false;    // 纯静音段（标点从句停顿）
    // 这条 WAV 的谱形状（e10/e50/e90 + 平坦度）。只在 wav_only 时有意义：
    // 无噪声方案要按它的 e10/e90 给四路自反馈通道布点。
    espk::WaveBand band;
    espk::WaveInfo wav;       // WAV 块（长度/峰值），用来算 espeak 的擦音时长
    // ── 由 espeak 的 CalcLengths / CalcPitches 端口算出来的结果 ───────────
    int stress = 0;           // 0..7（8 = emphasized）
    int amp = 20;             // espeak 的音量档（stress_amps[stress]）
    int length_mod = 256;     // p->length：256 = 100%，帧长/擦音时长都乘它
    std::vector<uint8_t> env; // 音高包络（128 × 0..255，espeak 的 pitch 单位）
    int p1 = 55, p2 = 55;     // 包络两端对应的 pitch 单位（0..255）
    double f0_start = 120;    // 段首/段尾的 F0（Hz），由包络端点换算，仅供打印与排版
    double f0_end = 120;
};

// ── espeak 的语言级参数（逐条来自源码的表，不是拟合值）─────────────────────
// stress_lengths / stress_amps：setlengths.c 的 CalcLengths 用它算元音时长与音量
// lengthen_tonic / max_lengthmod：同上（tr_languages.c:297 与各语言分支）
// length_mods / length_mods0：setlengths.c 的 length_mods_en / length_mods_en0
// tunes：voice 文件的 `tunes` 行（en）或 `intonation N` → punct_to_tone[N]
struct LangParams {
    int stress_lengths[8] = {182, 140, 220, 220, 220, 240, 260, 280};
    int stress_amps[8] = {18, 18, 20, 20, 20, 22, 22, 20};
    int lengthen_tonic = 20;
    int max_lengthmod = 500;
    bool eoc_lengthen = true;   // !(stress_flags & S_NO_EOC_LENGTHEN)
    const int* length_mods = nullptr;
    const int* length_mods0 = nullptr;
    int tune[6] = {0, 1, 2, 3, 0, 0};  // default_tunes（tr_languages.c:220）
    bool tone_language = false;
};

// setlengths.c:750-777，逐字复制（10×10，行 = next2 的 length_mod，列 = next 的）
const int kLengthModsEn[100] = {
    100, 120, 100, 105, 100, 110, 110, 100,  95, 100,
    105, 120, 105, 110, 125, 130, 135, 115, 125, 100,
    105, 120,  75, 100,  75, 105, 120,  85,  75, 100,
    105, 120,  85, 105,  95, 115, 120, 100,  95, 100,
    110, 120,  95, 105, 100, 115, 120, 100, 100, 100,
    105, 120, 100, 105,  95, 115, 120, 110,  95, 100,
    105, 120, 100, 105, 105, 122, 125, 110, 105, 100,
    105, 120, 100, 105, 105, 122, 125, 110, 105, 100,
    105, 120,  95, 105, 100, 115, 120, 110, 100, 100,
    100, 120, 100, 100, 100, 100, 100, 100, 100, 100};
const int kLengthModsEn0[100] = {
    100, 150, 100, 105, 110, 115, 110, 110, 110, 100,
    105, 150, 105, 110, 125, 135, 140, 115, 135, 100,
    105, 150,  90, 105,  90, 122, 135, 100,  90, 100,
    105, 150, 100, 105, 100, 122, 135, 100, 100, 100,
    105, 150, 100, 105, 105, 115, 135, 110, 105, 100,
    105, 150, 100, 105, 105, 122, 130, 120, 125, 100,
    105, 150, 100, 105, 110, 122, 125, 115, 110, 100,
    105, 150, 100, 105, 105, 122, 135, 120, 105, 100,
    105, 150, 100, 105, 105, 115, 135, 110, 105, 100,
    100, 100, 100, 100, 100, 100, 100, 100, 100, 100};

// 标点 → 语调组（tr_languages.c:328-336 的 punctuation_to_tone，只取前 6 行）
//   行 = intonation_group，列 = 0 陈述 / 1 逗号 / 2 疑问 / 3 感叹
const int kPunctToTone[6][6] = {
    {0, 1, 2, 3, 0, 4},
    {0, 1, 2, 3, 0, 4},
    {5, 6, 2, 3, 0, 4},
    {5, 7, 1, 3, 0, 4},
    {8, 9, 10, 3, 0, 0},
    {8, 8, 10, 3, 0, 0}};

LangParams ParamsFor(const std::string& table) {
    LangParams p;
    p.length_mods = kLengthModsEn;
    p.length_mods0 = kLengthModsEn0;
    if (table == "cmn" || table == "yue" || table == "vi") {
        // tr_languages.c:1668，stress_lengths_zh / stress_amps_zh
        static const int len[8] = {230, 150, 230, 230, 230, 0, 240, 250};
        static const int amp[8] = {22, 16, 22, 22, 22, 22, 22, 22};
        for (int i = 0; i < 8; i++) { p.stress_lengths[i] = len[i]; p.stress_amps[i] = amp[i]; }
        p.length_mods0 = p.length_mods;  // 不延长末音节
        p.tone_language = true;
        return p;
    }
    if (table == "en") {
        static const int len[8] = {182, 140, 220, 220, 0, 0, 248, 275};
        for (int i = 0; i < 8; i++) p.stress_lengths[i] = len[i];
        return p;
    }
    // ja：voice 文件里只有 `intonation 4`，其余参数走默认
    p.tune[0] = kPunctToTone[4][0];
    p.tune[1] = kPunctToTone[4][1];
    p.tune[2] = kPunctToTone[4][2];
    p.tune[3] = kPunctToTone[4][3];
    return p;
}

// 把 voice 文件里的语言参数叠到 LangParams 上（espeak 的顺序是
// "先 SelectTranslator 定语言表，再读 voice 文件的 stressAmp/stressLength/
//  intonation/tunes 覆盖"，见 voices.c:552-560 + langopts.c:106-170）。
// ★ 这一步是"声音角色"的一半：f1/f5/anika 这些变体都写了 stressAdd，
//   anika 甚至重写了整套 stressLength/stressAmp —— 不叠加就还是默认男声的节奏。
void ApplyVoiceLangParams(const espk::VoiceParams& v, LangParams* lp) {
    for (int i = 0; i < 8; i++) {
        lp->stress_amps[i] = v.stress_amps[i];
        lp->stress_lengths[i] = v.stress_lengths[i];
    }
    // `intonation N`：N 的 bit0-7 就是 intonation_group，选 punct_to_tone 的第 N 行
    // （langopts.c:67-74）。N == 0 表示"照常看 tunes"，非 0 时用标点表。
    if (v.intonation > 0) {
        const int row = v.intonation & 0xFF;
        if (row >= 0 && row < 6) {
            for (int k = 0; k < 4; k++) lp->tune[k] = kPunctToTone[row][k];
        }
    }
}

// ── 内置音高包络（intonation.c:65-209）───────────────────────────────────
// 只搬我们真正用到的四个；其余索引回落到 fall。
//   fall(0) / rise(2) 是线性斜坡（源码里就是 255*(i/127) 与它的反向，逐项复核过）
//   frise(4) / frise2(6) 是硬编的曲线，逐字节照抄
const uint8_t* BuiltinEnv(int ix) {
    static const uint8_t kFall[128] = {
        0xff, 0xfd, 0xfa, 0xf8, 0xf6, 0xf4, 0xf2, 0xf0, 0xee, 0xec, 0xea, 0xe8, 0xe6, 0xe4, 0xe2, 0xe0,
        0xde, 0xdc, 0xda, 0xd8, 0xd6, 0xd4, 0xd2, 0xd0, 0xce, 0xcc, 0xca, 0xc8, 0xc6, 0xc4, 0xc2, 0xc0,
        0xbe, 0xbc, 0xba, 0xb8, 0xb6, 0xb4, 0xb2, 0xb0, 0xae, 0xac, 0xaa, 0xa8, 0xa6, 0xa4, 0xa2, 0xa0,
        0x9e, 0x9c, 0x9a, 0x98, 0x96, 0x94, 0x92, 0x90, 0x8e, 0x8c, 0x8a, 0x88, 0x86, 0x84, 0x82, 0x80,
        0x7e, 0x7c, 0x7a, 0x78, 0x76, 0x74, 0x72, 0x70, 0x6e, 0x6c, 0x6a, 0x68, 0x66, 0x64, 0x62, 0x60,
        0x5e, 0x5c, 0x5a, 0x58, 0x56, 0x54, 0x52, 0x50, 0x4e, 0x4c, 0x4a, 0x48, 0x46, 0x44, 0x42, 0x40,
        0x3e, 0x3c, 0x3a, 0x38, 0x36, 0x34, 0x32, 0x30, 0x2e, 0x2c, 0x2a, 0x28, 0x26, 0x24, 0x22, 0x20,
        0x1e, 0x1c, 0x1a, 0x18, 0x16, 0x14, 0x12, 0x10, 0x0e, 0x0c, 0x0a, 0x08, 0x06, 0x04, 0x02, 0x00};
    static const uint8_t kRise[128] = {
        0x00, 0x02, 0x04, 0x06, 0x08, 0x0a, 0x0c, 0x0e, 0x10, 0x12, 0x14, 0x16, 0x18, 0x1a, 0x1c, 0x1e,
        0x20, 0x22, 0x24, 0x26, 0x28, 0x2a, 0x2c, 0x2e, 0x30, 0x32, 0x34, 0x36, 0x38, 0x3a, 0x3c, 0x3e,
        0x40, 0x42, 0x44, 0x46, 0x48, 0x4a, 0x4c, 0x4e, 0x50, 0x52, 0x54, 0x56, 0x58, 0x5a, 0x5c, 0x5e,
        0x60, 0x62, 0x64, 0x66, 0x68, 0x6a, 0x6c, 0x6e, 0x70, 0x72, 0x74, 0x76, 0x78, 0x7a, 0x7c, 0x7e,
        0x80, 0x82, 0x84, 0x86, 0x88, 0x8a, 0x8c, 0x8e, 0x90, 0x92, 0x94, 0x96, 0x98, 0x9a, 0x9c, 0x9e,
        0xa0, 0xa2, 0xa4, 0xa6, 0xa8, 0xaa, 0xac, 0xae, 0xb0, 0xb2, 0xb4, 0xb6, 0xb8, 0xba, 0xbc, 0xbe,
        0xc0, 0xc2, 0xc4, 0xc6, 0xc8, 0xca, 0xcc, 0xce, 0xd0, 0xd2, 0xd4, 0xd6, 0xd8, 0xda, 0xdc, 0xde,
        0xe0, 0xe2, 0xe4, 0xe6, 0xe8, 0xea, 0xec, 0xee, 0xf0, 0xf2, 0xf4, 0xf6, 0xf8, 0xfa, 0xfd, 0xff};
    static const uint8_t kFrise[128] = {
        0xff, 0xf4, 0xea, 0xe0, 0xd6, 0xcc, 0xc3, 0xba, 0xb1, 0xa8, 0x9f, 0x97, 0x8f, 0x87, 0x7f, 0x78,
        0x71, 0x6a, 0x63, 0x5c, 0x56, 0x50, 0x4a, 0x44, 0x3f, 0x39, 0x34, 0x2f, 0x2b, 0x26, 0x22, 0x1e,
        0x1a, 0x17, 0x13, 0x10, 0x0d, 0x0b, 0x08, 0x06, 0x04, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x07, 0x08, 0x0a, 0x0c, 0x0e, 0x10, 0x13, 0x15, 0x17,
        0x1a, 0x1d, 0x1f, 0x22, 0x25, 0x28, 0x2c, 0x2e, 0x30, 0x32, 0x34, 0x36, 0x39, 0x3b, 0x3d, 0x40,
        0x42, 0x45, 0x47, 0x4a, 0x4c, 0x4f, 0x51, 0x54, 0x57, 0x5a, 0x5d, 0x5f, 0x62, 0x65, 0x68, 0x6b,
        0x6e, 0x71, 0x74, 0x78, 0x7b, 0x7e, 0x81, 0x85, 0x88, 0x8b, 0x8f, 0x92, 0x96, 0x99, 0x9d, 0xa0,
        0xa4, 0xa8, 0xac, 0xaf, 0xb3, 0xb7, 0xbb, 0xbf, 0xc3, 0xc7, 0xcb, 0xcf, 0xd3, 0xd7, 0xdb, 0xe0};
    static const uint8_t kFrise2[128] = {
        0xff, 0xf9, 0xf4, 0xee, 0xe9, 0xe4, 0xdf, 0xda, 0xd5, 0xd0, 0xcb, 0xc6, 0xc1, 0xbd, 0xb8, 0xb3,
        0xaf, 0xaa, 0xa6, 0xa1, 0x9d, 0x99, 0x95, 0x90, 0x8c, 0x88, 0x84, 0x80, 0x7d, 0x79, 0x75, 0x71,
        0x6e, 0x6a, 0x67, 0x63, 0x60, 0x5d, 0x59, 0x56, 0x53, 0x50, 0x4d, 0x4a, 0x47, 0x44, 0x41, 0x3e,
        0x3c, 0x39, 0x37, 0x34, 0x32, 0x2f, 0x2d, 0x2b, 0x28, 0x26, 0x24, 0x22, 0x20, 0x1e, 0x1c, 0x1a,
        0x19, 0x17, 0x15, 0x14, 0x12, 0x11, 0x0f, 0x0e, 0x0d, 0x0c, 0x0a, 0x09, 0x08, 0x07, 0x06, 0x05,
        0x05, 0x04, 0x03, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x03, 0x04, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0a, 0x0b, 0x0c, 0x0e, 0x0f, 0x10, 0x12, 0x13, 0x15, 0x17, 0x18, 0x1a, 0x1c, 0x1e, 0x20};
    switch (ix) {
        case 2: return kRise;
        case 4: return kFrise;
        case 6: return kFrise2;
        default: return kFall;
    }
}

// 从音素串里切音素：用"当前表 + includes 链"的已知名字做最长匹配。
// ★ 支持 **多语言混写**：espeak-ng 的 -x 输出在切换语言时插入 `(en)` / `(cmn)` /
//   `(ja)` 这样的表名标记（translate.c 的 SWITCH 音素打印成 `(表名)`）。原来只按
//   单一表解析，混写时会把 `(en)` 里的 e / n 当成音素、h@l'oU 一个也认不出。
//   现在遇到 `(名字)` 就切换活动表。
// ★ 空格是词边界：en 的 -x 输出用空格分词但**不加** `_|`，中文/日文加 `_|`。
//   两者都插一个"边界"伪音素（code = phonPAUSE_VSHORT = 23），下游统一处理。
// ── pitch 单位 → Hz ──────────────────────────────────────────────────────
// SetPitch2()（wavegen.c:1150-1177）：
//   base  = voice->pitch_base * pitch_adjust_tab[p]/128        （-p 参数）
//   range = voice->pitch_range * R/50                          （--range 参数）
//   base -= (range - pitch_range)*18
//   Hz<<12 = (env·(p1 + (p2−p1)·v/256)·range/2 >> 8) + base
// voice->pitch_base / pitch_range 来自 voice 文件的 `pitch a b`：
//   pitch_base = (a−9)<<12、pitch_range = (b−a)*108（voices.c:610-611）
// 默认 a=80 b=118 ⇒ 71.0 … 198.7 Hz，而 f3 的 `pitch 140 240` 就是把整句抬高约一个八度。
espk::PitchCtx g_pitch;        // 由 --voice / --pitch / --range 决定，main() 里填
const espk::VoiceParams* g_voice = nullptr;  // 共振峰缩放用（wavegen.c:1261-1274）

// 音高包络取值：env[0..127] 是 0..255 的 pitch 单位，映射到 p1…p2（见上）。
int EnvAt(const Seg& s, double u) {
    const int ix = std::clamp(static_cast<int>(std::lround(u * (espk::kEnvLen - 1))), 0,
                              static_cast<int>(espk::kEnvLen) - 1);
    return s.env.empty() ? 0 : s.env[static_cast<size_t>(ix)];
}

double PitchAt(const Seg& s, double u) {
    const double e = EnvAt(s, u);
    return s.p1 + e * (s.p2 - s.p1) / 256.0;
}

double HzAt(const Seg& s, double u) { return g_pitch.Hz(s.p1, s.p2, EnvAt(s, u)); }

// ── CalcLengths 端口（setlengths.c:551-672）────────────────────────────────
// 元音时长 = 帧长之和 × p->length/256，其中 p->length 由四层系数相乘得到。
// 只对元音做；擦音/塞音的时长在分段时就按 WAV 块长度定好了（DoSample2）。
void ApplyLengths(std::vector<Seg>* segs, const LangParams& lp, const espk::SpeedParams& sp) {
    // len_speeds 来自 SetSpeed()（setlengths.c:228-241）：
    //   speeds[k] = speed_lookup[wpm−80] · speedf[k] / 256，speedf = {256,238,232}
    // ★ 175 wpm 时 x = speed_lookup[95] = 87 ⇒ {87, 80, 78}。
    //   ⚠ 表的注释是"每行第一个 wpm"，95 落在 "87,86,85,84,83 // 175" 这一行的
    //     第一格，不是行尾。读成 218 会让整句长 2.5 倍。
    const int* len_speeds = sp.len_speeds;
    const int n = static_cast<int>(segs->size());
    for (int i = 0; i < n; i++) {
        Seg& s = (*segs)[i];
        if (s.is_pause || s.tok.type != 2) continue;
        if (s.frames.empty()) continue;

        // more_syllables：本词里本音节之后还有几个元音（到词边界/从句为止）
        int more_syllables = 0;
        bool end_of_clause = false;
        int j = i + 1;
        for (; j < n; j++) {
            const Seg& q = (*segs)[j];
            if (q.is_pause) {
                if (q.tok.is_clause) {
                    end_of_clause = true;
                    break;
                }
                if (q.tok.code == 23 || q.tok.code == 10 || q.tok.code == 11) break;  // 词边界
                continue;
            }
            if (q.tok.type == 2) more_syllables++;
        }

        // next / next2 的 length_mod（跳过 0 时长的边界伪段，等价于 intonation 里的
        // "if PAUSE_VSHORT is followed by a pause, then use that"）
        auto ph_at = [&](int from, int nth) -> const Seg* {
            for (int k = from; k < n; k++) {
                const Seg& q = (*segs)[k];
                if (q.is_pause && q.dur_ms < 1.0) continue;
                if (--nth == 0) return &q;
            }
            return nullptr;
        };
        const Seg* nx = ph_at(i + 1, 1);
        const Seg* nx2 = ph_at(i + 1, 2);
        int next_mod = nx ? nx->tok.length_mod : 9;   // 9 = 词尾/停顿（LENGTH_MOD_LIMIT-1）
        int next2_mod = nx2 ? nx2->tok.length_mod : 0;
        if (next_mod >= 10) next_mod = 9;
        if (next2_mod >= 10) next2_mod = 0;

        int stress = std::clamp(s.stress, 0, 7);
        if (stress <= 1) stress ^= 1;  // 交换 diminished / unstressed（setlengths.c:559）
        int amp = lp.stress_amps[stress];
        if (s.stress >= 8) amp = 25;   // emphasized
        s.amp = amp;

        int length_mod;
        if (more_syllables == 0) {
            length_mod = lp.length_mods0 ? lp.length_mods0[next2_mod * 10 + next_mod] : 100;
        } else {
            length_mod = lp.length_mods ? lp.length_mods[next2_mod * 10 + next_mod] : 100;
        }
        length_mod *= len_speeds[more_syllables == 0 ? 0 : (more_syllables == 1 ? 1 : 2)];
        length_mod /= 128;

        int slen = lp.stress_lengths[stress];
        if (slen == 0) slen = lp.stress_lengths[6];
        length_mod = length_mod * slen / 128;

        // 从句末音节延长：越短的元音延长越多（setlengths.c:653-659）
        if (end_of_clause && lp.eoc_lengthen) {
            const int base_len = std::min(255, s.tok.std_length * 2);
            length_mod = length_mod * (256 + (280 - base_len) / 3) / 256;
        }
        // 上限（tr_languages.c:296 的 max_lengthmod = 500，175 wpm 下再乘 len_speeds[0]）
        const int cap = lp.max_lengthmod * len_speeds[0] / 128;
        if (length_mod > cap) length_mod = cap;

        s.length_mod = length_mod;
        s.dur_ms = s.dur_ms * length_mod / 256.0;

        // ★ DoSpect2 的下限（synthesize.c:864-866、941-945）：
        //   length_min = samplerate/70 = 315 samples ≈ 14.3 ms；
        //   长元音（std_length >= LOPT_LONG_VOWEL_THRESHOLD = 95）再 ×2 ≈ 28.6 ms。
        //   序列总长不足时按比例拉长。没有这一步，某些 voice 变体会把元音压到
        //   2 ms（一个 F0 周期都不到）—— 实测 anika 的 stressLength 把
        //   stress_lengths[4] 写成 4，`你好世界` 的三个元音全变成 2 ms 的记录，
        //   波形上只剩一条脉冲，自检与听感都是坏的。
        {
            const bool long_vowel = (s.tok.std_length >= 95);
            const double length_min_ms = (1000.0 / 70.0) * (long_vowel ? 2.0 : 1.0);
            if (s.dur_ms > 0.0 && s.dur_ms < length_min_ms) s.dur_ms = length_min_ms;
        }
    }
    // 元音被压缩后，帧内插值的总长也要跟着变（SampleFrames 用的是 u ∈ [0,1]，
    // 与绝对时长无关，所以这里只改段时长即可）。
}

// ── 普通话音高（CalcPitches_Tone 的子集，intonation.c:766-912）────────────
// 每个字的音高 = Tone() 的 min/max（pitch 单位）+ 那条 Tone 自己的 128 点包络。
// 另外补上 espeak 做的三处变调（源码里写死在 CalcPitches_Tone 里）：
//   214 + 214 → 前字 35       51 + 51 → 前字 53
//   轻声 11 跟随前字：35→22、33→33、214→44
struct ToneSlot {
    int p1 = 55, p2 = 55;
    std::vector<uint8_t> env;
};

bool LookupTone(const espk::Data& data, int table, const std::string& name, ToneSlot* out) {
    int tb = -1, ix = -1;
    if (!data.FindByName(table, name, &tb, &ix)) return false;
    const espk::Phoneme p = data.Get(tb, ix);
    out->p1 = p.start_type;
    out->p2 = p.end_type;
    out->env = data.PitchEnv(p.program);
    if (out->env.size() != espk::kEnvLen)
        out->env.assign(BuiltinEnv(0), BuiltinEnv(0) + espk::kEnvLen);
    return true;
}

void ApplyTonesCmn(std::vector<Seg>* segs, const espk::Data& data, const LangParams& lp,
                   int table) {
    (void)lp;
    // 先按声调名换算出实际要用的调（变调只改前一字的名字）
    std::vector<std::string> use;
    use.reserve(segs->size());
    for (const Seg& s : *segs) use.push_back(s.tok.has_tone ? s.tok.tone_name : std::string());

    for (size_t i = 0; i < segs->size(); i++) {
        if ((*segs)[i].is_pause || (*segs)[i].tok.type != 2) continue;
        const std::string& cur = use[i];
        if (cur == "11" || cur.empty()) {
            // 轻声：跟随前一个非轻声音节（跨词边界；源码只用上一个字）
            for (size_t k = i; k-- > 0;) {
                if ((*segs)[k].is_pause || use[k].empty() || use[k] == "11") continue;
                if (use[k] == "35") use[i] = "22";
                else if (use[k] == "33") use[i] = "33";
                else if (use[k] == "214") use[i] = "44";
                break;
            }
        }
        // 前字变调
        if (i + 1 < use.size()) {
            if (use[i] == "214" && use[i + 1] == "214") use[i] = "35";
            else if (use[i] == "51" && use[i + 1] == "51") use[i] = "53";
        }
    }

    for (size_t i = 0; i < segs->size(); i++) {
        Seg& s = (*segs)[i];
        if (s.is_pause) continue;
        if (s.tok.type != 2) {
            // 声调只给元音；其余音素跟随前一段的终点，避免音高跳变
            if (i > 0) {
                s.p1 = (*segs)[i - 1].p2;
                s.p2 = s.p1;
                s.env.assign(espk::kEnvLen, 255);
            }
            continue;
        }
        std::string nm = use[i];
        if (nm.empty()) nm = "55";  // 无标记 → 一声
        ToneSlot ts;
        if (!LookupTone(data, table, nm, &ts) && !LookupTone(data, table, "55", &ts)) {
            ts.p1 = 50;
            ts.p2 = 55;
            ts.env.assign(BuiltinEnv(0), BuiltinEnv(0) + espk::kEnvLen);
        }
        s.p1 = ts.p1;
        s.p2 = ts.p2;
        s.env = ts.env;
    }
}

// ── 英语/日语音高（CalcPitches / calc_pitches2，intonation.c:660-700）──────
// 四段结构：prehead（第一个主重音之前）→ body（到调核）→ nucleus（调核）→ tail。
// 调核是"最响的那一下"，它的落差（nucleus_max − nucleus_min）就是句子落下去的地方。
void ApplyPitchesSyllable(std::vector<Seg>* segs, const espk::Data& data, const LangParams& lp,
                          const std::string& table_name) {
    (void)table_name;
    std::vector<size_t> syl;
    for (size_t i = 0; i < segs->size(); i++)
        if (!(*segs)[i].is_pause && (*segs)[i].tok.type == 2) syl.push_back(i);
    if (syl.empty()) return;

    // 语调组：tune[] 里的值要么是 intonations 的索引（文件里有同名记录），
    // 要么是硬编 tone_head/nucleus 的行号。en 的 `tunes s1 c1 q1 e1` 是前者。
    int tune_ix = lp.tune[0];
    for (int t = 0; t < 4; t++) {
        // 我们只区分陈述/逗号/疑问/感叹四类，这里统一用陈述句的 tune；
        // 从句边界通过 tail 的落差体现（见 §2.2）。
        (void)t;
    }
    const std::vector<espk::Tune>& tunes = data.tunes();
    const espk::Tune* T = nullptr;
    if (tune_ix >= 0 && tune_ix < static_cast<int>(tunes.size())) T = &tunes[tune_ix];
    static const espk::Tune kFallback = [] {
        espk::Tune t;
        t.prehead_start = 46; t.prehead_end = 57;
        t.head_start = 78; t.head_end = 50;
        t.nuc0_max = 64; t.nuc0_min = 8;
        t.nuc1_max = 70; t.nuc1_min = 18;
        t.tail_start = 24; t.tail_end = 12;
        return t;
    }();
    if (!T) T = &kFallback;

    // 重音位置：number_pre = 第一个主重音；tone_posn = 最后一个最高重音
    int n_pre = static_cast<int>(syl.size());
    int tone_posn = 0;
    int max_stress = -1;
    for (size_t k = 0; k < syl.size(); k++) {
        const int st = (*segs)[syl[k]].stress;
        if (st >= 4 && n_pre == static_cast<int>(syl.size())) n_pre = static_cast<int>(k);
        if (st >= max_stress) {
            max_stress = st;
            tone_posn = static_cast<int>(k);
        }
    }
    if (max_stress < 4) n_pre = static_cast<int>(syl.size());  // 没有主重音 → 全部当 prehead
    const int tail_n = static_cast<int>(syl.size()) - tone_posn - 1;

    auto set_pitch = [&](int k, int base, int drop, int env_ix) {
        Seg& s = (*segs)[syl[static_cast<size_t>(k)]];
        const int p2 = base;
        const int p1 = base + std::abs(drop);
        s.p1 = std::min(p1, p2);
        s.p2 = std::max(p1, p2);
        const int e = (drop < 0) ? 2 : env_ix;
        s.env.assign(BuiltinEnv(e), BuiltinEnv(e) + espk::kEnvLen);
    };

    // prehead 梯度
    for (int k = 0; k < n_pre; k++) {
        const int span = T->prehead_end - T->prehead_start;
        const int v = n_pre > 1 ? T->prehead_start + span * k / (n_pre - 1) : T->prehead_end;
        set_pitch(k, v, -4, 0);
    }
    // body：主重音之间按 steps 均分 head_start → head_end
    const int body_n = std::max(0, tone_posn - n_pre);
    for (int k = n_pre; k < tone_posn; k++) {
        const int span = T->head_end - T->head_start;
        const int v = body_n > 1 ? T->head_start + span * (k - n_pre) / (body_n - 1) : T->head_end;
        const int drop = std::max(9, std::abs(span) / std::max(1, body_n));  // drops_0 ≈ 9..23
        set_pitch(k, v, drop, T->stressed_env);
    }
    // nucleus
    {
        const int k = std::clamp(tone_posn, 0, static_cast<int>(syl.size()) - 1);
        const int hi = tail_n == 0 ? T->nuc0_max : T->nuc1_max;
        const int lo = tail_n == 0 ? T->nuc0_min : T->nuc1_min;
        const int env_ix = tail_n == 0 ? T->nuc0_env : T->nuc1_env;
        Seg& s = (*segs)[syl[static_cast<size_t>(k)]];
        s.p1 = std::min(lo, hi);
        s.p2 = std::max(lo, hi);
        s.env.assign(BuiltinEnv(env_ix), BuiltinEnv(env_ix) + espk::kEnvLen);
    }
    // tail 梯度
    for (int k = tone_posn + 1; k < static_cast<int>(syl.size()); k++) {
        const int span = T->tail_end - T->tail_start;
        const int den = std::max(1, tail_n - 1);
        const int v = T->tail_start + span * (k - tone_posn - 1) / den;
        set_pitch(k, v, 4, 0);
    }

    // 非元音跟随前一段终点（避免音高跳变）
    for (size_t i = 0; i < segs->size(); i++) {
        Seg& s = (*segs)[i];
        if (s.is_pause || s.tok.type == 2) continue;
        s.p1 = (i > 0) ? (*segs)[i - 1].p2 : 55;
        s.p2 = s.p1;
        s.env.assign(espk::kEnvLen, 255);
    }
}

std::vector<Token> ParsePhonemes(const std::string& s, const espk::Data& data, int table,
                                 int* unmatched) {
    std::vector<Token> out;

    // 每个表的名字表按需构建（长名优先，保证 t_s\ 先于 t）
    std::vector<std::vector<std::pair<std::string, std::pair<int, int>>>> cache(
        static_cast<size_t>(data.table_names().size()));
    std::vector<char> built(cache.size(), 0);
    auto names_for = [&](int t) -> const std::vector<std::pair<std::string, std::pair<int, int>>>& {
        if (t >= 0 && t < static_cast<int>(cache.size()) && !built[static_cast<size_t>(t)]) {
            cache[static_cast<size_t>(t)] = data.AllPhonemes(t);
            auto& v = cache[static_cast<size_t>(t)];
            std::sort(v.begin(), v.end(),
                      [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
            built[static_cast<size_t>(t)] = 1;
        }
        static const std::vector<std::pair<std::string, std::pair<int, int>>> kEmpty;
        if (t < 0 || t >= static_cast<int>(cache.size())) return kEmpty;
        return cache[static_cast<size_t>(t)];
    };

    if (unmatched) *unmatched = 0;
    bool pending_stress = false;
    int pending_stress_level = 0;  // 0 无 / 3 次重音 `,` / 4 主重音 `'`
    bool pending_boundary = false;
    bool pending_clause = false;   // `-x` 的换行 = 从句边界
    int active = table;
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if (c == '(') {
            const size_t close = s.find(')', i);
            if (close != std::string::npos) {
                const std::string nm = s.substr(i + 1, close - i - 1);
                const int t2 = data.table_index(nm);
                if (t2 >= 0) active = t2;
                i = close + 1;
                continue;
            }
        }
        if (c == '\n' || c == '\r') {
            pending_clause = true;
            pending_boundary = true;
            i++;
            continue;
        }
        if (c == ' ' || c == '\t') {
            pending_boundary = true;
            i++;
            continue;
        }
        if (c == '\'' || c == ',') {
            pending_stress = true;
            pending_stress_level = (c == '\'') ? 4 : 3;
            i++;
            continue;
        }
        bool hit = false;
        // ★ 搜索顺序：**本表自己的条目**优先，然后才是 includes 链，最后回落到
        //   --lang 的主表。原因有两个实测出来的坑：
        //     1) en 的 includes 链末端是 base1，而 base1 里有个叫 `1` 的 **pause**
        //        音素（code 17）。混写时 espeak 输出的声调数字 `1`（`h@44loU11`）
        //        会先撞上它，被当成停顿 → 凭空插一堆 293 ms 静音。
        //        声调数字只存在于 cmn 本表，必须优先匹配本表。
        //     2) 混写时外文词也带声调数字，而数字只在 cmn 表里，所以还要回落到主表。
        for (int pass = 0; pass < 4 && !hit; pass++) {
            const int tb = (pass < 2) ? active : table;
            // pass 0/2 = 本表，pass 1/3 = includes 链
            const bool own_only = (pass % 2 == 0);
            const auto& list = names_for(tb);
            for (const auto& nm : list) {
                if (own_only && nm.second.first != tb) continue;
                if (s.compare(i, nm.first.size(), nm.first) != 0) continue;
            espk::Phoneme p = data.Get(nm.second.first, nm.second.second);
            Token t;
            t.code = p.code;
            t.name = nm.first;
            t.type = p.type;
            t.start_type = p.start_type;
            t.end_type = p.end_type;
            t.std_length = p.std_length;
            t.length_mod = p.length_mod;
            t.table = nm.second.first;
            t.index_in_table = nm.second.second;
            t.stress_level = pending_stress_level;
            // 声调音素：名字全数字且 type==stress 且 start_type 非 0
            // （cmn 的 Tone(p1,p2,env) 编译成 start_type/end_type）
            bool all_digit = !t.name.empty();
            for (char d : t.name)
                if (d < '0' || d > '9') all_digit = false;
            if (p.type == 1 && all_digit && p.start_type != 0) {
                t.has_tone = true;
                t.tone_program = p.program;
            }
            if (p.type == 2) { pending_stress = false; pending_stress_level = 0; }
            // ★ 混写时 espeak 会给外文词的元音也挂上中文声调数字（cmn 声库读英文
            //   就是 `h@55l'oU55`）。这类元音本身来自 en 表，不该套中文调型，
            //   否则英文单词会读成"一声"。所以按音素**自己所属的表**判断。
            const std::string& tn = data.table_names()[static_cast<size_t>(nm.second.first)];
            t.tone_table = (tn == "cmn" || tn == "yue" || tn == "vi");
            // 词边界伪音素：espeak 的 `_|`（phonPAUSE_VSHORT，std_length=1 ⇒ 2 ms，
            // 被 min_pause 抬到 5 ms）。连续出现（`_|` 后面紧跟空格）只保留一个。
            if (pending_boundary && !(!out.empty() && out.back().type == 0)) {
                Token b;
                b.code = 23;
                b.name = "_|";
                b.type = 0;
                b.std_length = 1;
                b.length_mod = 5;
                b.is_clause = pending_clause;
                out.push_back(b);
            }
            pending_boundary = false;
            pending_clause = false;
            out.push_back(t);
            i += nm.first.size();
            hit = true;
            break;
            }
        }
        if (!hit) {
            if (unmatched) (*unmatched)++;
            i++;
        }
    }
    if (pending_boundary) {
        Token b;
        b.code = 23;
        b.name = "_|";
        b.type = 0;
        b.std_length = 1;
        b.length_mod = 5;
        b.is_clause = pending_clause;
        out.push_back(b);
    }
    return out;
}

// 把声调挂到它前面的元音上（-x 输出里声调排在元音之后）
void AssignTones(std::vector<Token>* toks) {
    for (size_t i = 1; i < toks->size(); i++) {
        if ((*toks)[i].has_tone && (*toks)[i - 1].type == 2) {
            (*toks)[i - 1].has_tone = true;
            (*toks)[i - 1].tone_name = (*toks)[i].name;
            (*toks)[i - 1].start_type = (*toks)[i].start_type;
            (*toks)[i - 1].end_type = (*toks)[i].end_type;
        }
    }
}

double PhonemeDurationMs(const Token& t, const std::vector<espk::Frame>& frames) {
    int sum = 0;
    for (const espk::Frame& f : frames) sum += f.length;
    if (sum > 0) return sum;
    if (t.type == 2 || t.type == 8 || t.type == 3) return 80.0;
    if (t.type == 6 || t.type == 7) return 90.0;
    if (t.type == 4 || t.type == 5) return 50.0;
    return 40.0;
}

struct Options {
    // 目标芯片。默认 YM2151（历史路径，产物逐字节不变）。
    //   opm = YM2151：8 通道全片 CSM，噪声走 ch7（唯一有噪声通道的）
    //   opn = YM2203：只有 ch3 的 4 个算子 ⇒ 4 路共振峰，固定关噪声
    //   opl = YM3812：全片 9 通道 CSM ⇒ 最多 9 路（本实现用 4 路），没有噪声
    // 两条新路径的寄存器约束见 docs/CSM-OPN-OPL.md。
    Chip chip = Chip::kOpm;
    uint32_t chip_clock = kChipClock;
    std::string data_dir = "refs/espeak-ng/build/espeak-ng-data";
    // espeak 的 voice 规格：语言名，可带变体后缀 `+f3` / `+anika`。
    // 这就是"声音角色"的入口 —— 变体文件里的 pitch/formant/stressAmp/intonation
    // 全套参数都会生效（见 espeak_voice.h）。
    std::string voice = "cmn";
    std::string table;        // 强制音素表（默认随 voice 的语言走）
    std::string phonemes;     // 直接给音素串（调试用，跳过文本前端）
    std::string text;         // 命令行文本
    std::string txt;          // 文本文件（可中英日混写）
    std::string out;
    int speed_wpm = 120;      // espeak 的 -s：每分钟词数（听感定稿：120 比 175 清楚）
    int wordgap = 0;          // espeak 的 -g：词间停顿（1 单位 = 30 ms）
    // 音节间停顿（**毫秒**，直接给数字）。默认 0 = 关。
    // ★ 与 wordgap 的分工：wordgap 只认 espeak 的 `_|`（词边界），而中文的"词"
    //   常常是两三个字 —— `你好` 的音素串是 `ni214X'Au214`，两个字之间**没有**
    //   `_|`，所以 wordgap 再怎么调也做不到"每个字断开"。这个参数按音节插，
    //   专门解决中文咬字不清的问题（用户原话："实际上会让中文的音节变得更清晰"）。
    int syllable_gap = 0;     // 音节间静音（ms），0 = 不插
    int pitch_param = 50;     // espeak 的 -p：0..99，50 = 原音高
    int range_param = 50;     // espeak 的 -R：0..99，50 = 原音域
    int formant_gain = 8;     // 共振峰 → TL 的整体偏置
    double f0_base = 120.0;   // 只有拿不到音高包络时用的兜底 F0
    bool noise = true;
    // 辅音激励方式（三选一）：
    //   noise = ch7 的 LFSR 噪声发生器（默认，中文效果好）
    //   csm   = **同一组 ch0..ch3 的 CSM 载波**（CX5M ROM 的做法）
    //   off   = 辅音不出声（只为对照）
    bool cons_csm = false;
    bool cons_off = false;
    // 共振峰通道数：4（默认，CX5M ROM 的形态）或 8（把 F5..F7 也搬出来）。
    // ★ 8 通道必须关噪声：YM2151 的噪声走 **ch7** 的 C2 输出
    //   （ym2151.c:1416 chan7_calc，env = volume_calc(op+3); /* C2 */，
    //    1459-1466 `if (noise & 0x80) chanout[7] += ±noiseout`），
    //   所以 ch7 不可能同时是载波和噪声源。8 通道时自动降级为 --cons csm。
    int channels = 4;
    // ★ 只有 --chip opl3 有意义：在 bank 1 的 ch9 上叠一条五声音阶，用来证明
    //   "软件 CSM 是逐通道的，语音只占 ch0..3"。其余芯片忽略此开关。
    bool music = false;
    bool tag_name = true;     // 把朗读文本写进输出文件名
    bool wav = false;         // 同时渲染 .wav（libvgm 进程内）
    bool check = false;       // 渲染后跑 SpeechCheck 自检
    bool verbose = false;     // 打印每个音素段
};

// ── 文本前端（进程内 libespeak-ng）────────────────────────────────────────
// ★ 这里曾经是"写临时 txt + 临时 .bat + system() 调 espeak-ng.exe + 读回
//   临时输出"。改成链 libespeak-ng 之后：一次调用拿到音素串，而且顺带拿到
//   **每个从句的停顿时长与语调类型**（terminator 位域），不用再回原文猜标点。
//
// Phonemizer 是重量级单例（espeak_Initialize 会装载全部音素表与词典），
// 整个进程只初始化一次；切换 voice 只要 espeak_SetVoiceByName()。
espk::Phonemizer* PhonemizerFor(const std::string& data_dir, std::string* err) {
    static espk::Phonemizer* inst = nullptr;
    static std::string inited_dir;
    if (inst && inited_dir == data_dir) return inst;
    delete inst;
    inst = new espk::Phonemizer();
    if (!inst->Init(data_dir, err)) {
        delete inst;
        inst = nullptr;
        return nullptr;
    }
    inited_dir = data_dir;
    return inst;
}

struct Phonemized {
    std::string text;                  // 拼好的音素串（从句之间是换行）
    std::vector<int> clause_pause_ms;  // 第 i 个从句之后该停多久
    std::vector<int> clause_inton;     // 第 i 个从句的语调类型（0/1/2/3/4）
    std::vector<std::string> runs;     // 混写时每段用的声库 + 文本（仅供打印）
};

// ── txt 混写支持 ─────────────────────────────────────────────────────────
// 一个 .txt 里同时出现中文、英文、日文时，不能只用一个声库：
//   cmn 声库读英文还行（它自己会切到 (en) 子过程），但读假名完全错；
//   ja 声库读中文会按日文汉字音读，也是错的。
// 所以按 **书写系统** 切段，每段用自己的声库，再把音素串拼起来。
// 拼接用 `_|`（phonPAUSE_VSHORT：espeak 自己词边界也用它），并给每段加
// `(声库名)` 前缀，ParsePhonemes 会据此切换音素表。
enum class Script { CJK, KANA, LATIN };

Script ScriptOf(uint32_t cp) {
    if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF)) return Script::KANA;
    if ((cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0x20000 && cp <= 0x2FA1F))
        return Script::CJK;
    return Script::LATIN;
}

// UTF-8 简单解码（只需要长度与码点，不需要严格校验）
uint32_t DecodeUtf8(const std::string& s, size_t i, size_t* len) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        *len = 1;
        return c;
    }
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
        *len = 2;
        return ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
        *len = 3;
        return ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
               (static_cast<unsigned char>(s[i + 2]) & 0x3F);
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
        *len = 4;
        return ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
               ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) |
               (static_cast<unsigned char>(s[i + 3]) & 0x3F);
    }
    *len = 1;
    return c;
}

struct TextRun {
    std::string text;
    std::string voice;
};

// 切段规则：先按书写系统分组；空白与标点跟着当前段走（没有当前段就跟着下一段）。
// 拉丁段用 **主声库**（cmn 会自己切 (en)，英文照样读对）；
// 假名段用 ja；纯汉字段用 cmn。主声库是 ja 时反过来：汉字按日文读，拉丁仍走 ja 的子过程。
// ★ 变体后缀（+f3）要跟到每个子声库上，否则女声在切段后就变回默认男声。
std::vector<TextRun> SplitRuns(const std::string& text, const std::string& main_voice) {
    std::vector<TextRun> runs;
    std::string cur;
    Script cur_script = Script::LATIN;
    bool have_cur = false;
    std::string pending;  // 尚未归属的空白/标点

    std::string main_lang = main_voice;
    std::string variant;
    const size_t plus = main_voice.find('+');
    if (plus != std::string::npos) {
        main_lang = main_voice.substr(0, plus);
        variant = main_voice.substr(plus);
    }
    auto voice_for = [&](Script sc) -> std::string {
        if (sc == Script::KANA) return "ja" + variant;
        if (sc == Script::CJK) return (main_lang == "ja" ? "ja" : "cmn") + variant;
        return main_voice;  // 拉丁：交给主声库（cmn 内部会切 en）
    };
    auto flush = [&]() {
        if (!cur.empty()) {
            TextRun r;
            r.text = pending + cur;
            r.voice = voice_for(cur_script);
            runs.push_back(r);
            pending.clear();
            cur.clear();
        }
        have_cur = false;
    };

    for (size_t i = 0; i < text.size();) {
        size_t len = 1;
        const uint32_t cp = DecodeUtf8(text, i, &len);
        const Script sc = ScriptOf(cp);
        const bool is_space_or_punct =
            (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' || cp == 0x3000) ||
            (cp >= 0x21 && cp <= 0x2F) || (cp >= 0x3001 && cp <= 0x303F) ||
            (cp >= 0xFF01 && cp <= 0xFF0F);
        if (is_space_or_punct) {
            if (have_cur)
                cur += text.substr(i, len);
            else
                pending += text.substr(i, len);
            i += len;
            continue;
        }
        if (!have_cur) {
            have_cur = true;
            cur_script = sc;
            cur.clear();
        } else if (sc != cur_script) {
            flush();
            have_cur = true;
            cur_script = sc;
            cur.clear();
        }
        cur += text.substr(i, len);
        i += len;
    }
    flush();
    if (!pending.empty() && !runs.empty()) runs.back().text += pending;
    return runs;
}

// ── 文本 → 音素串（进程内）────────────────────────────────────────────────
// pure_latin=false 时按书写系统切段，每段用自己的声库，再把音素串拼起来；
// 拼接口加 `(声库名)` 前缀，ParsePhonemes 会据此切换音素表。
Phonemized PhonemizeText(const Options& o, const std::string& text) {
    Phonemized out;
    std::string err;
    espk::Phonemizer* ph = PhonemizerFor(o.data_dir, &err);
    if (!ph) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return out;
    }

    const std::vector<TextRun> runs = SplitRuns(text, o.voice);
    bool first = true;
    for (const TextRun& r : runs) {
        if (!ph->SetVoice(r.voice, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return out;
        }
        const std::vector<espk::Clause> cls = ph->Phonemize(r.text, r.voice);
        for (const espk::Clause& c : cls) {
            if (!first) out.text += "\n";
            // ★ 混写时给每段加表名标记，ParsePhonemes 靠它切音素表
            if (runs.size() > 1) out.text += "(" + c.voice + ")";
            out.text += c.phonemes;
            out.clause_pause_ms.push_back(c.pause_ms);
            out.clause_inton.push_back(c.intonation);
            first = false;
        }
        out.runs.push_back("[" + r.voice + "] " + r.text);
    }
    return out;
}

bool ReadTextFile(const std::string& path, std::string* out) {
    FILE* f = utf8::Fopen(path, "rb");
    if (!f) return false;
    out->clear();
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
    std::fclose(f);
    if (out->size() >= 3 && static_cast<unsigned char>((*out)[0]) == 0xEF &&
        static_cast<unsigned char>((*out)[1]) == 0xBB &&
        static_cast<unsigned char>((*out)[2]) == 0xBF)
        out->erase(0, 3);
    return true;
}

void Usage() {
    std::printf(
        "txt2vgm —— 文本 → CSM 语音 VGM（进程内完成，无需外部 espeak-ng.exe）\n"
        "\n"
        "基本用法：\n"
        "  txt2vgm --data <espeak-ng-data> --voice cmn --text \"你好世界\" -o out.vgm\n"
        "  txt2vgm --data ... --voice en --txt notes.txt -o out.vgm --wav --check\n"
        "  txt2vgm --data ... --chip opn --voice en --text \"hello\" -o out.vgm --check\n"
        "  txt2vgm --list-voices           列出全部声音角色（voices/!v/*）\n"
        "\n"
        "输入（三选一）：\n"
        "  --text \"文本\"        命令行文本（UTF-8，可直接给中文/日文）\n"
        "  --txt FILE, -f FILE  文本文件，可中英日混写（按书写系统自动切声库）\n"
        "  --phonemes \"ni35XA\"  直接给音素串（调试用，跳过文本前端）\n"
        "\n"
        "目标芯片：\n"
        "  --chip NAME          默认 opm（YM2151）。另有 opn（YM2203）、opl（YM3812）、\n"
        "                       opl3（YMF262）。\n"
        "      opm / ym2151   8 通道 CSM，共振峰路数由 --channels 决定（4 或 8）\n"
        "      opn / ym2203   ★ 只用 ch3 特殊模式（4 个算子），ch1/ch2 还能放 BGM；\n"
        "                     通道数固定 4，噪声关闭（辅音改用 CSM 载波）\n"
        "      opl / ym3812   9 通道 CSM，但整片芯片让给语音；噪声关闭。\n"
        "                    ★ 回放必须用带 ymfm 级实现的播放器（Furnace / MAME）；\n"
        "                      libvgm 的 fmopl 不给 OPL 定时器计时，会整段静音。\n"
        "      opl3 / ymf262  ★ YMF262 没有硬件 CSM（0x08 bit7 是死位），改软件逐通道\n"
        "                    重触发：每 1/F0 秒 key-off→key-on 一次。18 个通道里语音\n"
        "                    只占 ch0..3，其余可放 BGM（--music 就是证据）。\n"
        "                    回放同样需要 ymfm（命令是 VGM 1.51 的 0x5E/0x5F）。\n"
        "  --chip-clock HZ      覆盖主时钟（一般不用改）\n"
        "\n"
        "语音 + 音乐共存（只对 opl3 有效）：\n"
        "  --music              在 bank-1 的 ch9 上叠一条五声音阶（220..392 Hz，\n"
        "                       0.28 s 一个音），用来证明语音只占 ch0..3。\n"
        "\n"
        "声音角色：\n"
        "  --voice NAME         语言名或「语言+变体」：cmn / en / ja / cmn+f3 / en+anika …\n"
        "                       变体定义在 espeak-ng-data/voices/!v/，里面有 pitch、\n"
        "                       formant、stressAmp、intonation 等参数，全部照读。\n"
        "                       数字变体也认：+1..+5 = m1..m5（男），+11..+15 = f1..f5（女）。\n"
        "  --list-voices        列出可用变体\n"
        "\n"
        "语速与停顿：\n"
        "  --speed WPM          语速，每分钟词数（默认 120；范围 80..450）\n"
        "  --wordgap N          词/字之间额外停顿，1 单位 = 30 ms（默认 0）\n"
        "                       （★ 比 espeak 手册的 10 ms/单位大 3 倍：10 ms 时听不出区别）\n"
        "  --syllable-gap MS    音节之间插静音，单位是**毫秒**（默认 0 = 关）。\n"
        "                       ★ 与 --wordgap 的区别：wordgap 只认 espeak 的 `_|`\n"
        "                       （词边界），而中文的词常是两三个字（`你好` 里两个字之间\n"
        "                       没有 `_|`），所以字与字之间要断只能靠这个参数。\n"
        "                       仅对声调语言（cmn/yue/vi）生效；建议 60~150 ms。\n"
        "  --pitch P            音高 0..99（默认 50 = 原音高，越大越高）\n"
        "  --range R            音域 0..99（默认 50 = 原音域，越大起伏越大）\n"
        "\n"
        "音色：\n"
        "  --cons noise|csm|off 辅音激励方式（默认 noise）\n"
        "      noise = ch7 的 LFSR 噪声发生器（YM2151 独有，中文效果好）\n"
        "      csm   = 复用 CSM 载波（CX5M ROM 的做法，不依赖噪声通道）\n"
        "      off   = 辅音不出声（只为对照）\n"
        "  --channels 4|8, -c N 共振峰通道数（默认 4）。\n"
        "      4 = F1..F4（CX5M ROM 的形态）；8 = 把 F5..F7 也搬出来，谐波更完整。\n"
        "      ★ 8 通道必须关噪声：YM2151 的噪声直接加在 ch7 的 C2 输出上\n"
        "        （ym2151.c chan7_calc），ch7 不可能同时当载波和噪声源，\n"
        "        所以 --channels 8 会自动降级为 --cons csm。\n"
        "      ★ 非 opm 芯片忽略此参数：opn 固定 4（ch3 的 4 个算子），opl 固定 9，\n"
        "        opl3 固定 4（bank 0 的 ch0..3；剩下的 14 个通道留给 BGM）。\n"
        "  --formant-gain N     共振峰 → TL 的整体偏置（默认 8，越小越响）\n"
        "  --f0 HZ              拿不到音高包络时的兜底基频（默认 120）\n"
        "\n"
        "输出：\n"
        "  -o FILE              输出 VGM（同时写同名 .csv 寄存器表）\n"
        "                       默认把朗读文本拼进文件名：a.vgm → a_你好世界.vgm\n"
        "  --no-tag             文件名不带朗读文本\n"
        "  --wav                再用渲染核出一份 .wav（opm 走 libvgm，opn/opl 走 ymfm）\n"
        "  --check              渲染后跑自检（与 wavcheck 同一份判据），失败退出码 1\n"
        "  --verbose            打印每个音素段的时长/记录数/F0\n"
        "\n"
        "  ★ `--cons fb`（四路算子自反馈混沌）已被听感否掉，参数不再接受。\n");
}

// 噪声周期档按音素挑（实测见 CX5M-CSM-ENGINE-CHOICE.md §1.5）：
//   0x1E 质心 9.2 kHz / 0x1C 约 6.9 kHz / 0x18 约 4.2 kHz / 0x08 约 1.7 kHz
int NoisePeriodFor(const std::string& name) {
    if (name == "s" || name == "s." || name == "s\\") return 0x1E;
    if (name == "S;" || name == "S" || name == "C" || name == "tS;" || name == "t_s\\")
        return 0x1C;
    if (name == "f" || name == "ph" || name == "p\\") return 0x18;
    if (name == "z" || name == "z." || name == "v" || name == "d_z\\") return 0x14;
    if (name == "h" || name == "X") return 0x08;
    return 0x18;
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& b) {
    FILE* f = utf8::Fopen(path, "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", path.c_str());
        return false;
    }
    size_t n = std::fwrite(b.data(), 1, b.size(), f);
    std::fclose(f);
    return n == b.size();
}

void WritePatch(VgmWriter* vgm, Chip chip, uint32_t clock);   // 见下方三芯片实现

void WritePatchOpm(VgmWriter* vgm) {
    // 全部 8 通道都是 ALG=7（四算子并联）、无反馈 —— 这正是 CX5M ROM 用的形态：
    // 语音路径从不写 0x20+ch，芯片复位默认就是 ALG=0；而 csm2vgm 实测表明
    // ALG=7（4 个算子都是载波）才能让 TL 直接当"这条正弦多响"用。
    // ★ 不设 FB：ROM 里没有任何 0x20+ch 的写点，见 docs/CX5M-CONSONANT-RECIPE.md §2。
    for (int ch = 0; ch < 8; ch++)
        vgm->Reg(static_cast<uint8_t>(0x20 + ch), 0xC7);
    for (int op = 0; op < 32; op++) {
        vgm->Reg(static_cast<uint8_t>(0x40 + op), 0x01);  // DT1=0 MUL=1
        vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);  // TL 静音
        vgm->Reg(static_cast<uint8_t>(0x80 + op), 0x1F);  // AR=31
        vgm->Reg(static_cast<uint8_t>(0xA0 + op), 0x00);
        vgm->Reg(static_cast<uint8_t>(0xC0 + op), 0x00);
        vgm->Reg(static_cast<uint8_t>(0xE0 + op), 0x00);  // D1L=0 RR=0
    }
    for (int ch = 0; ch < 8; ch++) vgm->Reg(static_cast<uint8_t>(0x08 + ch), 0x00);
    vgm->Reg(0x18, 0x00);
    vgm->Reg(0x19, 0x00);
    vgm->Reg(0x1A, 0x80);
    vgm->Reg(0x1B, 0x00);
    vgm->Reg(0x0F, 0x00);
    vgm->Reg(0x14, 0x9F);
}

// YM2203：只有 ch3 的 4 个算子，MUL=1（纯正弦）、AR=31（CSM 硬要求）、RR=0。
// ch1/ch2 的算子全部 TL=0x7F 静音，这样它们不会因为残留状态出声。
void WritePatchOpn(VgmWriter* vgm) {
    for (int slot = 0; slot < 4; slot++) {
        for (int ch = 0; ch <= 1; ch++) {
            const uint8_t base = static_cast<uint8_t>(0x30 + slot * 4 + ch);
            vgm->Reg(base + 0x00, 0x01);
            vgm->Reg(base + 0x10, 0x7F);
            vgm->Reg(base + 0x20, 0x1F);
            vgm->Reg(base + 0x30, 0x00);
            vgm->Reg(base + 0x40, 0x00);
            vgm->Reg(base + 0x50, 0x0F);
            vgm->Reg(base + 0x60, 0x00);
        }
    }
    for (int fm = 0; fm < 4; fm++) {
        const uint8_t base = csmchip::OpnParamBase(fm);
        vgm->Reg(base + 0x00, 0x01);   // DT=0, MUL=1
        vgm->Reg(base + 0x10, 0x7F);   // TL 静音（每记录再写）
        vgm->Reg(base + 0x20, 0x1F);   // KS=0, AR=31
        vgm->Reg(base + 0x30, 0x00);   // AM off, DR=0
        vgm->Reg(base + 0x40, 0x00);   // SR=0
        vgm->Reg(base + 0x50, 0x00);   // SL=0, RR=0（不衰减，共振峰撑满 F0 周期）
        vgm->Reg(base + 0x60, 0x00);   // SSG-EG off
    }
    vgm->Reg(0xB2, 0x07);   // ch3：ALG=7，4 算子并联
    // ★ CSM 必须在这里就打开（0x27 bit7-6 == 10 且 bit0 = load Timer A）：
    //   记录循环里只改 0x24/0x25（周期），从不重写 0x27 的 load 位 ——
    //   那位只在 0→1 的那一刻装载定时器（Nemesis 实机结论）。
    //   此刻 4 路 TL 都还是 0x7F，所以打开后是静音的，第一条记录才出声。
    vgm->Reg(0x24, static_cast<uint8_t>((csmchip::OpnTaFor(150.0, kOpnClock) >> 2) & 0xFF));
    vgm->Reg(0x25, static_cast<uint8_t>(csmchip::OpnTaFor(150.0, kOpnClock) & 0x03));
    vgm->Reg(0x27, 0x81);   // CSM + load Timer A
}

// YM3812：9 通道各用载波当一条正弦，调制器 TL 拉满。
// ★ 0x20 的 bit4（KSR=1）是 CSM 出声的必要条件 —— OPL 的瞬时起音判据是
//   eg_rate >= 62，KSR=0 时 AR=15 只到 60，而 CSM 的 key-off 在 1 个采样后就来。
void WritePatchOpl(VgmWriter* vgm, int nband) {
    for (int ch = 0; ch < 9; ch++) {
        for (int op = 0; op < 2; op++) {
            const int r = csmchip::OplOff(ch, op);
            const bool carrier = (ch < nband && op == 1);
            vgm->Reg(static_cast<uint8_t>(0x20 + r), 0x11);   // AM/VIB=0, EG=0, KSR=1, MUL=1
            vgm->Reg(static_cast<uint8_t>(0x40 + r), 0x3F);   // TL 静音（每记录再写载波）
            vgm->Reg(static_cast<uint8_t>(0x60 + r), 0xF0);   // AR=15, DR=0
            vgm->Reg(static_cast<uint8_t>(0x80 + r), 0x00);   // SL=0, RR=0
            vgm->Reg(static_cast<uint8_t>(0xE0 + r), 0x00);   // 全正弦
            (void)carrier;
        }
        vgm->Reg(static_cast<uint8_t>(0xC0 + ch), 0x01);      // 两算子并联
    }
    // ★ 打开 CSM 并启动 Timer A：0x08 bit7 = CSM，0x04 的 bit7 必须为 0
    //   （bit7=1 只是清 IRQ 标志，不会启动定时器 —— 最容易踩的坑）。
    //   bit6 屏蔽 Timer A 的 IRQ（VGM 里不需要中断）。
    vgm->Reg(0x02, static_cast<uint8_t>(csmchip::OplNaFor(150.0, kOplClock) & 0xFF));
    vgm->Reg(0x08, 0x80);
    vgm->Reg(0x04, 0x40 | 0x01);
}

// YMF262（OPL3）：软件 CSM。**没有** 0x08 bit7 可用（实测死位），所以：
//   · 每个通道的载波当一条正弦（与 OPL2 相同的两算子并联布局）
//   · 周期的起点由软件 key-off → key-on 制造（EmitOpl3Cycle）
//
// ★ 三条与 OPL2 不同的地方：
//   1. 只需要写 2 个算子寄存器组；但 NEW 模式（0x105 bit0）必须打开，否则
//      18 个通道全折到 out0，且 bank 1 的地址会被屏蔽（ymf262::write_address_hi
//      只在 newflag 时才保留 0x100）。
//   2. 输出路由：NEW 模式每通道的 0xC0 bit4..7 决定去哪 4 个输出。让 ch0 走
//      out0（bit4=1），其余通道也走 out0 —— 这样渲染端只要取一路，且不用关心
//      L/R 的 3 dB 差异。
//   3. AR 仍然要 15 且 KSR=1：软件重触发的 key-off 之后 1~2 个采样就 key-on，
//      与硬件 CSM 一样靠"瞬时起音"。
void WritePatchOpl3(VgmWriter* vgm, int nband) {
    // ★★ 0x105（NEW 模式）必须是**第一条** port-1 写。
    //   ymf262::write_address_hi() 在兼容模式下会把 0x100 位屏蔽掉
    //   （`if (newflag() == 0 && m_address != 0x105) m_address &= 0xff`），
    //   所以 NEW 模式没打开之前，所有 bank 1 的写都会落到 bank 0 的同名寄存器上
    //   ——实测的后果是 18 个通道全被改坏、BGM 轨一个音都不响。
    vgm->Reg16(0x105, 0x01);
    vgm->Reg(0xBD, 0x00);      // 不要 rhythm / LFO
    for (int ch = 0; ch < 18; ch++) {
        for (int op = 0; op < 2; op++) {
            const int r = csmchip::Opl3OpOff(ch, op);
            const int bank = csmchip::Opl3Bank(ch);
            const auto reg = static_cast<uint16_t>(r + 0x100 * bank);
            // 0x20：AM=0 VIB=0 EGTYP=0 KSR=1 MUL=1
            vgm->Reg16(static_cast<uint16_t>(reg + 0x20), 0x11);
            vgm->Reg16(static_cast<uint16_t>(reg + 0x40), 0x3F);   // TL 静音（每周期再写）
            vgm->Reg16(static_cast<uint16_t>(reg + 0x60), 0xF0);   // AR=15, DR=0
            vgm->Reg16(static_cast<uint16_t>(reg + 0x80), 0x00);   // SL=0, RR=0
            vgm->Reg16(static_cast<uint16_t>(reg + 0xE0), 0x00);   // 全正弦
        }
        // 0xC0：bit4 = 输出到 out0（NEW 模式只有置了输出位的通道才出声），
        //       bit0 = CNT=1（两算子并联）
        vgm->RegCh(ch, 0xC0, 0x11);
        // 频率先写成静音档（block 0/fnum 1），key 位先不置。
        vgm->RegCh(ch, 0xA0, 0x01);
        vgm->RegCh(ch, 0xB0, 0x00);
    }
    (void)nband;
}

// BGM 轨用 bank 1 的 ch9（第一个 18 通道模式下"语音之外"的通道）。
// 它同样两算子并联、调制器静音，只是载波 TL 给一个正常音量。
// 放这里而不是 WritePatchOpl3 里，是因为 --music 是可选开关。
void WritePatchOpl3Music(VgmWriter* vgm) {
    // TL 0x14：比语音载波（0x00..0x30 量级）轻约 15 dB，位置是"背景伴奏"。
    // 实测这个档位下语音四路的共振峰前后差 < 0.5 dB（1806/2540 Hz 上 −0.5/−0.3），
    // 而音乐音符本身在谱上高 15~20 dB，两条轨都听得见。
    vgm->RegOp(9, 1, 0x40, 0x14);
}

void WritePatch(VgmWriter* vgm, Chip chip, uint32_t clock) {
    switch (chip) {
        case Chip::kOpm: WritePatchOpm(vgm); break;
        case Chip::kOpn: WritePatchOpn(vgm); break;
        case Chip::kOpl: WritePatchOpl(vgm, 4); break;
        case Chip::kOpl3: WritePatchOpl3(vgm, 4); break;
    }
    (void)clock;
}

void WriteTeardown(VgmWriter* vgm, Chip chip) {
    switch (chip) {
        case Chip::kOpm:
            vgm->Reg(0x14, 0x33);
            vgm->Reg(0x0F, 0x00);
            for (int op = 0; op < 32; op++) vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);
            break;
        case Chip::kOpn:
            vgm->Reg(0x27, 0x40);   // 关 CSM（回到特殊模式）
            for (int fm = 0; fm < 4; fm++)
                vgm->Reg(static_cast<uint8_t>(csmchip::OpnParamBase(fm) + 0x10), 0x7F);
            break;
        case Chip::kOpl:
            vgm->Reg(0x08, 0x00);   // 关 CSM
            vgm->Reg(0x04, 0x40);   // 停定时器
            for (int ch = 0; ch < 9; ch++)
                vgm->Reg(static_cast<uint8_t>(0x40 + csmchip::OplOff(ch, 1)), 0x3F);
            break;
        case Chip::kOpl3:
            // 软件 CSM 没有定时器可关：全部 18 通道 key-off + 载波 TL 拉静音。
            for (int ch = 0; ch < 18; ch++) {
                vgm->RegOp(ch, 1, 0x40, 0x3F);
                vgm->RegCh(ch, 0xB0, 0x00);
            }
            break;
    }
    vgm->Wait(2048);
}

// ── 帧序列的连续取值 ─────────────────────────────────────────────────────
// espeak 的 wavegen 每 64 个样本把帧参数往下一帧线性推进（wavegen.c:753
// AdvanceParameters → peaks[ix].height1 += height_inc），所以两个关键帧之间是
// **连续斜坡**，不是跳变。我们这里按同样方式线性插值，再把结果量化到 CSM 的
// 每个 F0 周期上。
//
// ★ 这条路径是"每个字有 ADSR"的关键：帧自带 rms（每帧的 RMS 电平，见
//   spect.c:217 GetFrameRms），espeak 用它做包络（synthesize.c:397 set_frame_rms
//   的注释写得很直白："Each frame includes its RMS amplitude value, so to set a
//   new RMS just adjust the formant amplitudes by the appropriate ratio"）。
//   我们原来完全没用 rms，于是每个字是一块平的电平 —— 用户听到的"字字连读"。
// 共振峰通道上限：YM2151 一共 8 个 FM 通道（ch0..ch7），每个通道在 ALG=7 下
// 贡献一路"纯正弦"（C2 输出）。所以最多同时搬 8 条谱线。
constexpr int kMaxCh = 8;
// KC 的物理天花板：oct 7 的 B ≈ 4190 Hz（`KcToHz(0x7E)`）。
// ★ 超过它的峰必须 **丢掉而不是夹到上限** —— 夹会把几条不同的谐波堆到同一个
//   频率上互相拍频，整段周期性被破坏（实测 /s./ 的周期相关性从 0.9 掉到 0.5）。
constexpr double kKcCeilingHz = 4190.0;

struct FrameSample {
    double ffreq[7] = {0, 0, 0, 0, 0, 0, 0};
    double fheight[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    double rms = 0.0;
    bool ok = false;
};

// 取第 z 路共振峰的频率。espeak 一共 9 个峰（wavegen.c:1256-1265）：
//   z = 0..6 → ffreq[z]（F1..F7，来自帧数据）
//   z = 7    → **固定 7800 Hz**（peaks[7].freq = 7800*v->freq[7]）
//   z = 8    → 固定 9000 Hz
// 后两个是 espeak 为"空气感"预留的固定高频峰，帧里没有对应字段。
// 8 通道模式下我们只能给到 z = 7（7800 Hz），而它已经在 KC 天花板之上，
// 于是实际有效的路数是 6（F1..F6）—— 这仍比 4 路多出 F5/F6 两条真实谐波。
double FrameFreq(const FrameSample& fs, int z) {
    if (z >= 0 && z < 7) return fs.ffreq[z];
    if (z == 7) return 7800.0;
    return 0.0;
}

FrameSample SampleFrames(const std::vector<espk::Frame>& fr, double u) {
    FrameSample out;
    if (fr.empty()) return out;
    int total = 0;
    for (const espk::Frame& f : fr) total += f.length;
    if (u < 0) u = 0;
    if (u > 1) u = 1;
    const double pos = u * static_cast<double>(total);

    size_t i = 0;
    double acc = 0;
    for (; i + 1 < fr.size(); i++) {
        if (acc + fr[i].length > pos) break;
        acc += fr[i].length;
    }
    const espk::Frame& a = fr[i];
    double w = 0.0;
    if (i + 1 < fr.size() && a.length > 0)
        w = std::clamp((pos - acc) / static_cast<double>(a.length), 0.0, 1.0);
    const espk::Frame& b = (i + 1 < fr.size()) ? fr[i + 1] : a;

    for (int z = 0; z < 7; z++) out.ffreq[z] = a.ffreq[z] + (b.ffreq[z] - a.ffreq[z]) * w;
    for (int z = 0; z < 8; z++)
        out.fheight[z] = a.fheight[z] + (b.fheight[z] - a.fheight[z]) * w;
    out.rms = a.rms + (b.rms - a.rms) * w;
    out.ok = true;
    return out;
}

// ── 每个字的音量包络 ─────────────────────────────────────────────────────// 帧里的 rms 是 **总能量**（spect.c:217 GetFrameRms：把 9 个峰合成谐波谱后求
// 平方和再开方），而我们只搬 F1..F4 的 fheight，fheight 的落差远小于 rms 的落差：
//   cmn a 的 4 帧 rms = 50 / 104 / 80 / 30（≈ −6.4/−0.6/−2.3/−11 dB re 峰值）
//   同一批帧的 h1..h4 = 30/44/45/37 …（只有 −3.5 dB 落差）
// 所以直接用 fheight 会得到一个"几乎平的块"——这就是听感上"字字连读"的直接原因。
// espeak 自己是用 rms 调 fheight 的比率（synthesize.c:397 set_frame_rms：
//   "Each frame includes its RMS amplitude value, so to set a new RMS just adjust
//    the formant amplitudes by the appropriate ratio"，x = sqrt_tab[new*64/old]），
// 我们照同样的比率把 rms 换算成 TL 偏移，帧间再线性插值 —— 于是每个字自带
// 起音/峰/衰减，而且各字的深度不同（取决于它自己的 rms 序列）。
int RmsToTlOffset(double rms, double rms_peak);

// 停顿长度 ── 全部来自 espeak 源码，不是拍脑袋的：
//   * 擦音在词首：prepause 15 ms（setlengths.c:448）
//   * 塞音在词首：48 ms（还有后续音节）或 60 ms（句末/重读）（setlengths.c:425-432）
//   * 塞音前一个是擦音：25 ms（setlengths.c:424）
//   * 浊塞音接元音：40 ms（setlengths.c:483）
//   * 鼻音/流音在词首、前一个是元音：12 ms（setlengths.c:516）
//   * 标点造成的从句停顿：CLAUSE_* 值 ×10 ms（translate.h:236-243 →
//     translate.c:1157 `clause_pause = (terminator & CLAUSE_PAUSE) * 10`），
//     再乘 pause_factor/256（setlengths.c:271；175 wpm 时 ≈196/256 = 0.77）
int PrepauseMs(uint8_t prev_type, const Token& t, bool word_initial, bool tail) {
    switch (t.type) {
        case 4:  // 清塞音
            if (prev_type == 6 || prev_type == 7) return 25;
            return tail ? 60 : 48;
        case 5:  // 浊塞音
            return 40;
        case 6:
        case 7:  // 擦音（词首才有 prepause）
            return word_initial ? 15 : 0;
        case 3:
        case 8:  // 流音/鼻音：前一个是元音时给 12 ms
            return (word_initial && prev_type == 2) ? 12 : 0;
        default:
            return 0;
    }
}

// 标点 → 从句停顿（mS，未含 pause_factor）。数值就是 espeak 的 CLAUSE_* 里
// bit0-11 的值 ×10（translate.h:236-243，translate.c:1157 只取 (terminator & CLAUSE_PAUSE) * 10）：
//   CLAUSE_COMMA 20 → 200 ms / CLAUSE_COLON,SEMICOLON 30 → 300 / CLAUSE_PERIOD,QUESTION 40 → 400
//   / CLAUSE_EXCLAMATION 45 → 450 / CLAUSE_PARAGRAPH 70 → 700
int ClausePauseMs(const std::string& punc) {
    if (punc == ",") return 200;
    if (punc == ";") return 300;
    if (punc == ":") return 300;
    if (punc == "." || punc == "?" || punc == "!") return 400;
    return 0;
}

// 从原文里按出现顺序收集"从句边界要停多久"。espeak 的 -x 输出用 **换行** 分隔从句，
// 但换行本身不带时长信息 —— 时长来自终止符，所以要回到原文找标点。
// 文末没有标点时 espeak 只给 10 mS（translate.c:1883 `clause_pause = 10`）。
std::vector<double> ClausePauses(const std::string& text) {
    std::vector<double> out;
    bool any = false;
    for (size_t i = 0; i < text.size(); i++) {
        double ms = 0;
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            char s[2] = {static_cast<char>(c), 0};
            ms = ClausePauseMs(s);
        } else if (i + 2 < text.size()) {
            // UTF-8 全角标点（3 字节）：，。；：！？
            const std::string three = text.substr(i, 3);
            if (three == "，") ms = 200;
            else if (three == "；") ms = 300;
            else if (three == "：") ms = 300;
            else if (three == "。") ms = 400;
            else if (three == "？") ms = 400;
            else if (three == "！") ms = 400;
            if (ms > 0) i += 2;
        }
        if (ms > 0) {
            out.push_back(ms);
            any = true;
        }
    }
    if (!any) out.push_back(10.0);
    return out;
}

// ── espeak 的电平锚点 ────────────────────────────────────────────────────
// 三处源码定死了"一个音素该多响"：
//   1) 清/浊擦音与塞音走 WAV，wavegen.c:1007-1009 乘
//        value *= consonant_amp * general_amplitude;  value >>= 10;  value *= amp/32
//      consonant_amp = (90*26)/100 = 23（voices.c:282 与 wavegen.c:1123），
//      general_amplitude = 60（wavegen.c:58），amp = param*32/100（param=0 → 100%）。
//      合计 ×1.348。实测各 WAV 的峰值 ×1.348：
//        s 0.083→0.111  S 0.137→0.185  f 0.023→0.030  T 0.030→0.040
//        h 0.102→0.138  t 0.055→0.074  p 0.042→0.057  k 0.086→0.116  (FS)
//      而元音在 espeak 里是 −11…−16 dBFS ⇒ 擦音响度比元音低十几 dB，绝不会盖住共振峰。
//   2) 元音/响音走共振峰帧，电平由帧 rms 决定，再用 stress_amps 缩放
//      （cmn 的 stress_amps_zh[] = {22,16,22,22,22,22,22,22}，tr_languages.c:1668）。
//   3) 带 WAV 的浊擦音（如 s.）是 **WAV 与共振峰混音**，混入的嗓音幅度是
//      amplitude_v = amplitude*consonant_ampv*15/100（wavegen.c:1142），即只有 15%。
//     ★ 原来我们对这类音素既放满幅共振峰又加满幅噪声，双重叠上去就"噪声盖住共振峰"。
constexpr double kRmsRef = 112.0;        // 观测到的最大帧 rms（cmn Au 的 112）
constexpr double kConsonantVoicedMix = 0.15;  // 浊擦音里混进来的嗓音比例（waveform.c:1142 的 15%）

// ── 噪声幅度：不是 dB 刻度，是线性 ────────────────────────────────────────
// ★ 这是核对 libvgm 的 YM2151 核心之后才发现的（之前按 0.7526 dB/单位算是错的）：
//   ym2151.c:1143   op->tl = (v & 0x7f) << 3      // 7bit TL → env，步长 8
//   ym2151.c:1465   noiseout = (env ^ 0x3ff) * 2; // 幅度 = (1023 − env)·2，**线性**
//   所以噪声通道的 TL 是"线性衰减"，不是对数衰减：
//       dB(TL) = 20·log10((1023 − 8·TL)/1023) + k
//   实测（周期 0x1E，TL=0 时 −19.6 dBFS）：
//       TL   0 → −19.6 | 32 → −22.1 | 64 → −25.6 | 96 → −31.7 | 112 → −37.7 | 127 → −62.9
//   与线性律逐点吻合。整段 127 档只有 43 dB 动态范围。
//   ⇒ 想要 −20 dBFS 只能写 TL≈0；想压到 −30 dBFS 要写 TL≈89。
//   （原来按 0.7526 dB/单位算，−19 dBFS 只给出 TL≈4，等于满幅噪声 —— 就是用户听到的
//     "噪声盖住共振峰"。）
constexpr double kNoiseRefDbfs = -18.3;  // TL=0、周期 0x18 时的实测 RMS（0x1E 略低 1.3 dB，忽略）

int NoiseTlForLevel(double dbfs) {
    // 反解 (1023 − 8·TL)/1023 = 10^((dbfs − ref)/20)
    double ratio = std::pow(10.0, (dbfs - kNoiseRefDbfs) / 20.0);
    if (ratio > 1.0) ratio = 1.0;
    if (ratio < 1.0 / 1023.0) return 127;
    int tl = static_cast<int>(std::lround(1023.0 * (1.0 - ratio) / 8.0));
    return std::clamp(tl, 0, 127);
}

// ── 无噪声辅音（--cons csm）：复用同一批 CSM 载波（4 或 8 路）─────────────
// 依据 `docs/CX5M-CONSONANT-RECIPE.md`：CX5M ROM 的语音路径只写
// `0x60..0x63`（4 路 TL）与 `0x28..0x2B`（4 路 KC），**没有噪声、没有 FB**。
// 辅音就是"同一批载波整体调轻 + KC 拉开 + 逐帧滑进元音"。
//
// 本工具的对应做法（espeak 的擦音没有共振峰帧，只有一条 WAV）：
//   * KC  ：取那条 WAV 谱的 e10..e90 对数等分中心（`WaveBand::center`）
//   * 倾斜：每段 1/3 倍频程能量（`WaveBand::band`，dB ≤ 0）→ 每路 TL 偏置
//   * 响度：整段功率对齐到目标 dBFS，两种模式可 A/B
//   * 滑音：段内 KC 从谱中心线性滑向后接元音第一帧的共振峰（ROM 的 locus 特征）
struct CsmPlan {
    static const int kMax = 8;
    bool ok = false;
    int n = 4;
    double hz[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    int tl[kMax] = {127, 127, 127, 127, 127, 127, 127, 127};
};

// n 路等幅时：段 RMS(dBFS) = kCsmLevelRef + 10·log10(Σ 10^(−0.7526·TL_k/10))
// kCsmLevelRef 由已有成品实测反解（`out/espeak/*.wav` 的 178 个元音段，
// 固定斜率 1 拟合），只影响绝对电平，不影响各路之间的比例。
constexpr double kCsmLevelRef = -7.4;

// 一路"死带"（那条 WAV 在这个频段里本来就没能量）不该参与功率求和，
// 否则它会按 σ 分摊走一部分目标功率，剩下的活路被一起压轻。
// 判据：相对最响那一路低 45 dB 以上 ⇒ 听不见，直接关掉（TL 127、Hz 记 0）。
constexpr double kDeadBandDb = -45.0;

CsmPlan CsmPlanFor(const espk::WaveBand& b, double target_dbfs, int nch) {
    CsmPlan p;
    if (!b.ok || b.center[0] <= 0) return p;
    p.n = std::clamp(nch, 1, CsmPlan::kMax);
    if (p.n > b.n) p.n = b.n;  // 谱只算了 b.n 路

    // 谱倾斜 → TL 偏置（能量低的那一路更轻）。band[k] ≤ 0 dB。
    bool live[CsmPlan::kMax] = {false, false, false, false, false, false, false, false};
    double tilt[CsmPlan::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int k = 0; k < p.n; k++) {
        p.hz[k] = b.center[k];
        live[k] = b.band[k] > kDeadBandDb && b.center[k] > 0.0;
        tilt[k] = live[k] ? std::clamp(-b.band[k] / 0.7526, 0.0, 60.0) : 0.0;
        if (!live[k]) {
            p.hz[k] = 0.0;
            p.tl[k] = 127;
        }
    }

    // 解 base：Σ_live 10^(−0.7526·(base+tilt_k)/10) = P
    double want = target_dbfs;
    if (want < -70.0) want = -46.0;
    const double p_total = std::pow(10.0, (want - kCsmLevelRef) / 10.0);
    double s = 0.0, pscale = 0.0;
    for (int k = 0; k < p.n; k++) {
        if (!live[k]) continue;
        const double g = std::pow(10.0, -0.7526 * tilt[k] / 10.0);
        s += g;
        pscale += 1.0;
    }
    if (s <= 0.0 || p_total <= 0.0) return p;
    // ★ 4 路与 8 路的口径统一：按 **每路平均功率** 折算，不是"总功率恒定"。
    //   8 路时能听到的高频谐波更多、整体更亮，主观上就比 4 路响；这里让每路
    //   保持同一电平，于是总功率自然增加 —— 这正符合"8 通道拿到完整谐波"的预期。
    const double ref_n = 4.0;
    const double p_each = p_total / ref_n;
    const double base = -10.0 / 0.7526 * std::log10(p_each / (s / pscale));
    for (int k = 0; k < p.n; k++)
        if (live[k])
            p.tl[k] = std::clamp(static_cast<int>(std::lround(base + tilt[k])), 0, 127);
    p.ok = true;
    return p;
}

// ★ 关键：**相对本音素自己的最大 rms**，不是相对全局参考。原因（实测踩过）：
//   fheight 本身已经携带了绝对响度（TL 由它算），rms 是 9 个峰的总能量。
//   两个都按绝对值用就重复计算了两遍：en 的 `l`（base1 的暗 l，fheight 45、rms 17）
//   本来只该比元音低十几 dB，双重折算后低了 30 dB，实测只有 −46.9 dBFS。
//   所以 rms 只用来做"这个音素内部的包络形状"：峰值处 0 dB，衰减处按比率压低。
int RmsToTlOffset(double rms, double rms_peak) {
    if (rms <= 0.5 || rms_peak <= 0.5) return 0;
    double ratio = rms / rms_peak;
    if (ratio > 1.0) ratio = 1.0;
    if (ratio < 0.06) ratio = 0.06;  // 最多压 24 dB，再低就没声了（espeak 的尾部也只是渐弱）
    const double db = -20.0 * std::log10(ratio);
    return static_cast<int>(std::lround(db / 0.7526));
}

// ── CSV 输出（表头驱动，4/8 通道共用一套代码）──────────────────────────────
// 列序：record,phoneme,char,block,attr,frame,tl0..tl{n-1},kc0..kc{n-1},
//       timerA_index,f0_hz,f1_hz..f{n}_hz,start_sample,period_samples,end_flag,
//       noise,aux,nch
// ★ nch 列是新增的：SpeechCheck 靠它知道要判几路共振峰（老文件缺这列时按 4 处理）。
std::string CsvHeader(int nch) {
    std::string s;
    s += "record,phoneme,char,block,attr,frame";
    for (int k = 0; k < nch; k++) s += ",tl" + std::to_string(k);
    for (int k = 0; k < nch; k++) s += ",kc" + std::to_string(k);
    s += ",timerA_index,f0_hz";
    for (int k = 0; k < nch; k++) s += ",f" + std::to_string(k + 1) + "_hz";
    s += ",start_sample,period_samples,end_flag,noise,aux,nch\n";
    return s;
}

// hz_override != nullptr 时用它写 f1_hz.. 列（OPN/OPL 的 kc 列存的是打包后的
// blk/fnum，不是 YM2151 的 KC，不能用 KcToHz 反算）。
std::string CsvLine(unsigned record, unsigned phoneme, int code, unsigned block, unsigned attr,
                    int frame, const int* tl, const uint8_t* kc, int nch, int idx, double f0,
                    unsigned start, unsigned period, int end_flag, int noise, int aux,
                    const double* hz_override = nullptr) {
    std::string s;
    char head[128];
    std::snprintf(head, sizeof(head), "%u,%u,%02X,%04X,%02X,%d", record, phoneme,
                  static_cast<unsigned>(code), block, attr, frame);
    s += head;
    for (int k = 0; k < nch; k++) {
        std::snprintf(head, sizeof(head), ",%d", tl[k]);
        s += head;
    }
    for (int k = 0; k < nch; k++) {
        std::snprintf(head, sizeof(head), ",%u", static_cast<unsigned>(kc[k]));
        s += head;
    }
    std::snprintf(head, sizeof(head), ",%d,%.1f", idx, f0);
    s += head;
    for (int k = 0; k < nch; k++) {
        std::snprintf(head, sizeof(head), ",%.1f",
                      hz_override ? hz_override[k] : KcToHz(kc[k]));
        s += head;
    }
    std::snprintf(head, sizeof(head), ",%u,%u,%d,%d,%d,%d\n", start, period, end_flag, noise, aux,
                  nch);
    s += head;
    return s;
}

// ── 输出文件名里带上朗读文本 ──────────────────────────────────────────────
// 听感反馈："下次输出的时候，要把这个文本带到文件名上，否则我都不知道他在念什么"。
// 规则：取文本的前若干**完整 UTF-8 字符**（不切半个汉字），把换行/空白/路径非法
// 字符统一换成 `_`，再插在扩展名之前。`--no-tag` 可关掉。
std::string PathSafeTag(const std::string& text, size_t max_bytes = 48) {
    std::string out;
    size_t i = 0;
    bool last_us = false;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = 1;
        if (c >= 0xF0) len = 4;
        else if (c >= 0xE0) len = 3;
        else if (c >= 0xC0) len = 2;
        if (i + len > text.size()) break;
        const std::string one = text.substr(i, len);
        i += len;
        // 空白与 Windows 文件名非法字符一律折成单个 `_`
        bool bad = (len == 1) && (c <= 0x20 || c == '\\' || c == '/' || c == ':' || c == '*' ||
                                  c == '?' || c == '"' || c == '<' || c == '>' || c == '|');
        if (bad) {
            if (!last_us && !out.empty()) out += '_';
            last_us = true;
            continue;
        }
        if (out.size() + len > max_bytes) break;
        out += one;
        last_us = false;
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = Utf8Args(argc, argv);
    const int nargs = static_cast<int>(args.size());
    Options o;
    bool list_voices = false;
    for (int i = 1; i < nargs; i++) {
        std::string a = args[i];
        auto next = [&](const char* def) -> std::string {
            if (i + 1 < nargs) return args[++i];
            return def;
        };
        if (a == "--chip") {
            const std::string v = next("opm");
            if (v == "opm" || v == "ym2151") { o.chip = Chip::kOpm; o.chip_clock = kChipClock; }
            else if (v == "opn" || v == "ym2203") { o.chip = Chip::kOpn; o.chip_clock = kOpnClock; }
            else if (v == "opl" || v == "ym3812") { o.chip = Chip::kOpl; o.chip_clock = kOplClock; }
            else if (v == "opl3" || v == "ymf262") {
                o.chip = Chip::kOpl3; o.chip_clock = kOpl3Clock;
            }
            else {
                std::fprintf(stderr,
                             "error: --chip wants opm|opn|opl|opl3, got '%s'\n", v.c_str());
                return 1;
            }
        }
        else if (a == "--chip-clock") o.chip_clock = static_cast<uint32_t>(std::strtoul(next("0").c_str(), nullptr, 0));
        else if (a == "--data") o.data_dir = next("");
        else if (a == "--voice" || a == "--lang" || a == "-v") o.voice = next("cmn");
        else if (a == "--list-voices") list_voices = true;
        else if (a == "--table") o.table = next("");
        else if (a == "--phonemes") o.phonemes = next("");
        else if (a == "--text") o.text = next("");
        else if (a == "-o" || a == "--out") o.out = next("");
        else if (a == "--f0") o.f0_base = std::atof(next("120").c_str());
        else if (a == "--speed" || a == "-s") o.speed_wpm = std::atoi(next("120").c_str());
        else if (a == "--wordgap" || a == "-g") o.wordgap = std::atoi(next("0").c_str());
        else if (a == "--syllable-gap" || a == "--sylgap")
            o.syllable_gap = std::atoi(next("0").c_str());
        else if (a == "--pitch" || a == "-p") o.pitch_param = std::atoi(next("50").c_str());
        else if (a == "--range" || a == "-R") o.range_param = std::atoi(next("50").c_str());
        else if (a == "--formant-gain") o.formant_gain = std::atoi(next("8").c_str());
        else if (a == "--txt" || a == "-f") o.txt = next("");
        else if (a == "--wav" || a == "--write-wav") o.wav = true;
        else if (a == "--check") { o.wav = true; o.check = true; }
        else if (a == "--verbose" || a == "-V") o.verbose = true;
        else if (a == "--no-noise") o.noise = false;
        else if (a == "--cons" || a == "--consonant") {
            const std::string v = next("noise");
            // noise（默认）= ch7 的 LFSR 噪声；csm = 复用 ch0..ch3 的 CSM 载波（ROM 做法）
            if (v == "noise") { o.noise = true; o.cons_csm = false; o.cons_off = false; }
            else if (v == "csm") { o.noise = false; o.cons_csm = true; o.cons_off = false; }
            else if (v == "off" || v == "none") {
                o.noise = false; o.cons_csm = false; o.cons_off = true;
            }
            else if (v == "fb" || v == "chaos") {
                std::fprintf(stderr,
                             "error: --cons fb 已废弃（四路自反馈混沌被听感否掉，\n"
                             "       多出 ROM 里不存在的激励源）。请用 --cons csm 或 --cons noise。\n");
                return 1;
            } else {
                std::fprintf(stderr, "error: --cons wants noise|csm|off, got '%s'\n", v.c_str());
                return 1;
            }
        }
        else if (a == "-h" || a == "--help") {
            Usage();
            return 0;
        } else if (a == "--channels" || a == "-c") {
            const int n = std::atoi(next("4").c_str());
            if (n != 4 && n != 8) {
                std::fprintf(stderr, "error: --channels wants 4 or 8, got %d\n", n);
                return 1;
            }
            o.channels = n;
        } else if (a == "--no-tag") {
            o.tag_name = false;
        } else if (a == "--music") {
            o.music = true;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
            Usage();
            return 1;
        }
    }
    if (list_voices) {
        const std::vector<std::string> vs = espk::ListVariants(o.data_dir);
        if (vs.empty()) {
            std::fprintf(stderr, "error: no voices under %s/voices/!v\n", o.data_dir.c_str());
            return 1;
        }
        std::printf("声音角色（--voice <语言>+<变体>）：\n");
        for (const std::string& v : vs) std::printf("  %s\n", v.c_str());
        std::printf("\n数字写法：+1..+5 = m1..m5（男声），+11..+15 = f1..f5（女声）\n");
        return 0;
    }
    if (o.phonemes.empty() && o.text.empty() && o.txt.empty()) {
        Usage();
        return 1;
    }

    // ★ 8 通道 ⇒ 必须关噪声。YM2151 的噪声发生器不是独立通道：它在
    //   chan7_calc 里把噪声直接加进 ch7 的输出
    //   （refs/libvgm/emu/cores/ym2151.c:1416 `chan7_calc`、
    //    1459-1466 `if (PSG->noise & 0x80) PSG->chanout[7] += ±noiseout`），
    //   而 ch7 又是最后一个 FM 通道。所以 ch7 不可能同时当第 8 路载波和噪声源。
    //   8 通道时自动降级为 --cons csm（辅音复用载波），并明确告知。
    // ★ YM2203 与 YM3812 没有可用的噪声通道做辅音：
    //   · YM2203 的 SSG 噪声是另一颗芯片（YM2149 部分），寄存器 0x06/0x07，
    //     本实现不写；ch3 的 4 个算子全被 CSM 占着。
    //   · YM3812 根本没有噪声发生器（OPL 的 rhythm 模式才能出噪声，且只 6 档）。
    //   所以两个新芯片一律 --cons csm（辅音复用同一批 CSM 载波）。
    if (o.chip != Chip::kOpm && o.noise) {
        o.noise = false;
        o.cons_csm = true;
        o.cons_off = false;
        const char* name = o.chip == Chip::kOpn ? "opn" : (o.chip == Chip::kOpl ? "opl" : "opl3");
        std::fprintf(stderr,
                     "note: --chip %s -> noise off (no usable noise channel), "
                     "consonants use CSM carriers\n",
                     name);
    }
    if (o.chip == Chip::kOpn && o.channels > 4) {
        o.channels = 4;
        std::fprintf(stderr, "note: --chip opn -> channels forced to 4 (ch3 has 4 operators)\n");
    }
    if (o.music && o.chip != Chip::kOpl3) {
        o.music = false;
        std::fprintf(stderr,
                     "note: --music only works with --chip opl3 (BGM on bank-1 ch9); ignored\n");
    }
    if (o.channels == 8 && o.noise) {
        o.noise = false;
        o.cons_csm = true;
        o.cons_off = false;
        std::fprintf(stderr,
                     "note: --channels 8 -> noise off (noise shares ch7's C2 output), "
                     "consonants use CSM carriers\n");
    }

    espk::Data data;
    if (!data.Load(o.data_dir)) {
        std::fprintf(stderr, "error: cannot load espeak-ng data from %s\n", o.data_dir.c_str());
        return 1;
    }

    // ── 读声音角色（语言 voice + 变体）───────────────────────────────────
    // ★ 这一步必须在选音素表之前：table 默认取 voice 的语言。
    espk::VoiceParams vp;
    std::string verr;
    if (!espk::ResolveVoice(o.data_dir, o.voice, &vp, &verr)) {
        std::fprintf(stderr, "error: %s\n", verr.c_str());
        std::fprintf(stderr, "       用 --list-voices 看可用的变体名\n");
        return 1;
    }
    std::string lang_of_voice = o.voice;
    {
        const size_t plus = lang_of_voice.find('+');
        if (plus != std::string::npos) lang_of_voice = lang_of_voice.substr(0, plus);
    }
    const std::string table_name = o.table.empty() ? lang_of_voice : o.table;
    const int table = data.table_index(table_name);
    if (table < 0) {
        std::fprintf(stderr, "error: no phoneme table named '%s'\n", table_name.c_str());
        return 1;
    }

    // 音高上下文：voice 的 pitch_base/pitch_range + -p/-R 参数
    g_pitch = espk::MakePitchCtx(vp, o.pitch_param, o.range_param);
    g_voice = &vp;

    const espk::SpeedParams sp = espk::SpeedFor(o.speed_wpm, vp.speed_percent);
    std::printf("voice=%s  name='%s'  table=%s  pitch %d..%d (%d..%d Hz at -p %d -R %d)\n",
                vp.identifier.c_str(), vp.name.c_str(), table_name.c_str(), vp.pitch1,
                vp.pitch2, static_cast<int>(std::lround(g_pitch.Hz(0, 0, 0))),
                static_cast<int>(std::lround(g_pitch.Hz(255, 255, 255))), o.pitch_param,
                o.range_param);
    std::printf("speed=%d wpm  len_speeds %d/%d/%d  wav %.3f  pause %.3f  wordgap %d\n",
                sp.wpm, sp.len_speeds[0], sp.len_speeds[1], sp.len_speeds[2],
                sp.wav_factor / 256.0, sp.pause_factor / 256.0, o.wordgap);

    // 输入三种来源：--phonemes（直接给音素串）> --text（命令行文本）> --txt（文件）
    // --txt 走"按书写系统切段 + 每段用自己的声库"，中/英/日可以混写在一个文件里。
    std::vector<int> clause_pause_ms;
    std::string phoneme_str = o.phonemes;
    if (phoneme_str.empty()) {
        if (!o.txt.empty()) {
            if (!ReadTextFile(o.txt, &o.text)) {
                std::fprintf(stderr, "error: cannot read %s\n", o.txt.c_str());
                return 1;
            }
        }
        const Phonemized ph = PhonemizeText(o, o.text);
        if (ph.text.empty()) {
            std::fprintf(stderr, "error: espeak produced no phonemes\n");
            return 1;
        }
        for (const std::string& r : ph.runs) std::printf("  run %s\n", r.c_str());
        std::printf("phonemes = %s\n", ph.text.c_str());
        phoneme_str = ph.text;
        clause_pause_ms = ph.clause_pause_ms;
    }

    int unmatched = 0;
    std::vector<Token> toks = ParsePhonemes(phoneme_str, data, table, &unmatched);
    if (toks.empty()) {
        std::fprintf(stderr, "error: no phonemes parsed from '%s'\n", phoneme_str.c_str());
        return 1;
    }
    AssignTones(&toks);

    LangParams lp = ParamsFor(table_name);
    ApplyVoiceLangParams(vp, &lp);
    std::printf("phonemes=%zu  unmatched=%d  tone_language=%s  intonation_group=%d\n",
                toks.size(), unmatched, lp.tone_language ? "yes" : "no", vp.intonation);

    // ── 段序列（一个音素一段，含停顿）──────────────────────────────────────
    // ★ 三个 st_length 语义（phoneme.h:241）：
    //     pause 音素：std_length 是 mS/2，`_|` 只有 1（≈2 ms，被 min_pause 抬到 5 ms）
    //     元音      ：std_length 也是 mS/2，但真正的时长由 CalcLengths 算出
    //     其它      ：0
    // 三个停顿系数全部来自 SetSpeed()（setlengths.c:246-278），随 --speed 变。
    const double pause_factor = sp.pause_factor / 256.0;
    const double wav_factor = sp.wav_factor / 256.0;
    const double clause_factor = sp.clause_pause_factor / 256.0;
    const double min_pause_ms = sp.min_pause;
    // 词间额外停顿（espeak 的 -g）：espeak 在词边界的 `_|` 上写
    // `phlist.length = option_wordgap*14`（phonemelist.c:476，mS/2 单位）。
    // ★ 两轮听感反馈把这里改了两遍：
    //   v4：7 ms/单位×wav_factor → 10 ms/单位（不缩放）。
    //   v5：**30 ms/单位**。原因是量出来的事实，不是猜的 ——
    //     `你好世界` 在 120 wpm 下只有 **2 处**可听的词边界（「好」「世」之后），
    //     10 ms/单位时 gap2 每处只加 20 ms、gap5 加 50 ms，总长只差 71/85 ms（5~6%），
    //     听感上确实"全部都一样"（用户原话）。要听出"断开"，每处至少要有 100 ms
    //     量级的静音，所以单位放大到 30 ms：
    //       gap1 = 30 ms/处（轻微）  gap2 = 60 ms/处（清楚）  gap5 = 150 ms/处（明显停顿）
    //     这比 espeak 手册的"10 ms/单位"大 3 倍，是**刻意的可听性修正**，
    //     与噪声电平减半同性质：以听感为准，文档里写明偏离。
    const double wordgap_ms = o.wordgap * 30.0;

    // 从句停顿：--phonemes 模式没有 terminator，回落到原文标点推断；
    // 进程内模式直接用 espeak 给的值（含 CLAUSE_PAUSE_LONG 的 ×32）。
    std::vector<double> clause_pauses;
    if (!clause_pause_ms.empty()) {
        for (int ms : clause_pause_ms) clause_pauses.push_back(ms);
    } else {
        clause_pauses = ClausePauses(o.text);
    }
    size_t clause_ix = 0;
    std::vector<Seg> segs;
    bool word_initial = true;
    uint8_t prev_type = 0;
    for (size_t i = 0; i < toks.size(); i++) {
        const Token& t = toks[i];

        // 纯声调标记已被前面的元音吸收
        if (t.has_tone && t.type == 1) continue;
        // `-`（code 20）/ `:`（code 12）这类 vowel2 记号只修饰前一个音素，
        // 自己不是发声单位 —— 原来它们会掉进"WAV-only 辅音"分支，凭空多一段噪声。
        if (t.type == 9) continue;

        if (t.type == 0) {
            double ms = 0;
            if (t.is_clause) {
                // 从句边界：时长来自原文终止符（translate.c:1157 `(terminator & CLAUSE_PAUSE)*10`）
                ms = clause_pauses.empty() ? 10.0 : clause_pauses[std::min(clause_ix, clause_pauses.size() - 1)];
                if (clause_ix + 1 < clause_pauses.size()) clause_ix++;
                ms = std::max(ms * clause_factor, 16.0);
            } else {
                ms = t.std_length * 2.0;
                if (ms <= 0) {
                    // `_|` 之外的 0 长停顿（`||` 等）只起"断开链接"作用
                    if (t.code != 23) {
                        word_initial = true;
                        continue;
                    }
                    ms = 2.0;
                }
                ms = std::max(ms * pause_factor, min_pause_ms);
                // --wordgap：词/字边界的 `_|` 再加一段。espeak 的做法是把
                // PAUSE_LONG 换成 PAUSE_SHORT 并写 length = wordgap*14（mS/2 单位），
                // 也就是"替换"而不是"叠加"，但它只在 wordgap > 0 时才这样做。
                if (o.wordgap > 0 && t.code == 23) ms += wordgap_ms;
            }
            Seg p;
            p.tok = t;
            p.is_pause = true;
            p.dur_ms = ms;
            segs.push_back(p);
            std::printf("  gap  (%-3s code %2d) %5.1f ms%s\n", t.name.c_str(), t.code, ms,
                        t.is_clause ? "  [clause]" : "");
            prev_type = 0;
            word_initial = true;
            continue;
        }

        Seg s;
        s.tok = t;
        // ★ 清擦音（phFRICATIVE = 6）与塞音（phSTOP = 4）在 espeak 里 **只播 WAV**：
        //   synthesize.c:1276-1281 `case phFRICATIVE: DoSample3(...)` 没有 DoSpect2。
        //   浊擦音（7）与浊塞音（5）才是 "FMT + addWav" 的混音，两者都要。
        const bool only_wave = (t.type == 4 || t.type == 6);
        if (!only_wave) {
            const size_t fmt = data.FmtAddr(t.table, t.index_in_table);
            if (fmt) {
                espk::Seq seq = data.ReadSeq(fmt);
                s.frames = seq.frames;
            }
        }
        s.wav_only = s.frames.empty() && !espk::IsVowel(t.type);

        // WAV 块：长度决定擦音/塞音的**时长**（DoSample2: std_length = wav_length），
        // rms 决定电平。原来时长是写死的 90/50 ms，比 espeak 短 70%。
        uint8_t wparam = 0;
        const espk::WaveInfo w = data.Wave(t.table, t.index_in_table, &wparam);
        s.wav = w;
        if (w.ok && w.rms > 0) {
            const double amp_pct = (wparam == 0) ? 100.0 : wparam;
            // wavegen.c:1007-1009 + voices.c:282 + wavegen.c:58 + synthesize.c:363
            const double gain = (23.0 * 60.0 / 1024.0) * (amp_pct / 100.0);
            s.wav_dbfs = 20.0 * std::log10(w.rms * gain);
            // 谱形状按本次要用的路数算（4 或 8），这样 center/band 与实际写入的
            // 通道一一对应；4 通道时仍取 e10..e90 的**四等分**，与旧产物逐字节一致。
            s.band = data.WaveSpectrum(t.table, t.index_in_table, o.channels);
        }

        // prepause：词首的擦音/塞音/鼻音要先静一会儿（setlengths.c:420-520），
        // control=1 走 wav_factor（synthesize.c:182）
        s.gap_ms = PrepauseMs(prev_type, t, word_initial, i + 1 >= toks.size()) * wav_factor;

        // 时长先按 espeak 的默认值填，CalcLengths 端口会覆盖元音
        int frame_sum = 0;
        for (const espk::Frame& f : s.frames) frame_sum += f.length;
        if (!s.frames.empty()) {
            s.dur_ms = frame_sum;  // 后乘 length_mod/256
        } else if (s.wav.ok && s.wav.bytes > 0) {
            // DoSample2：采样数 / 采样率 × wav_factor
            const int bytes = static_cast<int>(s.wav.bytes);
            const int samples = (s.wav.scale == 0) ? bytes / 2 : bytes;
            const double rate = data.samplerate() > 0 ? data.samplerate() : 22050.0;
            s.dur_ms = std::max(20.0, samples * 1000.0 / rate * wav_factor);
        } else {
            s.dur_ms = PhonemeDurationMs(t, s.frames);
        }
        s.stress = t.stress_level;
        s.length_mod = t.length_mod ? 256 : 256;

        prev_type = t.type;
        word_initial = false;
        segs.push_back(s);
    }
    if (segs.empty()) {
        std::fprintf(stderr, "error: nothing to synthesize\n");
        return 1;
    }

    // ── CalcLengths 端口：元音时长 = 帧长 × 四层系数（setlengths.c:551-672）──
    // 逐项对齐：
    //   length_mod = length_mods[next2.length_mod*10 + next.length_mod]
    //              × len_speeds[音节在词内的位置] / 128
    //              × stress_lengths[stress] / 128
    //   + 从句末音节延长：(256 + (280 − std_length*2)/3)/256
    ApplyLengths(&segs, lp, sp);

    // ── 音节间停顿（--syllable-gap）────────────────────────────────────────
    // ★ 为什么需要单独一个参数：`--wordgap` 只认 espeak 的 `_|`（**词**边界），
    //   而中文的"词"常常是两三个字 —— `你好` 的音素串是 `ni214X'Au214`，
    //   两个字之间**没有** `_|`，所以 wordgap 调到多大都做不到"每个字断开"。
    //   这个参数按**音节**插静音，专门解决中文咬字不清（用户原话：
    //   "实际上会让中文的音节变得更清晰"）。
    //
    // 音节起点：cmn 的每个音节都有一个声调标记，挂在它的**韵母**（type==2）上，
    // 所以"每个 type==2 的段"就是一个音节；它的起点是前面的声母串
    // （`ts.'ong`、`th'iE`、`j'y`），向前走到元音或停顿为止：
    //   `ni214X'Au214`（你好）  → 起点在 n、X      ← 第一个要新插
    //   `S;i55'a55n`（西安）    → 起点在 S;、a     ← 第二个要新插
    //   `ts.'ong55_| k'uo35_| …`（中国人）→ 起点前已有 `_|`，抬它
    // ★ 两种情况都要处理，而且**必须区别对待**：
    //   - 前面没有停顿 → 新插一段（`你好` 这类连写词，是主用例）；
    //   - 前面已有 `_|`  → 把那段**抬到**设定值。espeak 的 `_|` 只有 5 ms，
    //     随后的"短于 15 ms 丢弃"会把它整个删掉（`中国人` 三个字之间就没有
    //     任何静音了）。只做"新插"的话这类词完全没效果 —— 实测 `中国人`
    //     `--syllable-gap 80` 时插了 0 处。
    // ★ 必须在"相邻静音段合并"**之前**做：合并会把 `_|` 吞掉，之后向前回退
    //   就会跨过它，把前一个字的韵尾 `n` 当成下一个字的声母
    //   （`s'a55n_| n'iE35n` 会插到错的音素前面）。
    // 只在**声调语言**（cmn/yue/vi）上生效：英文的音节划分规则不同，
    // 日文是 mora，都不套用。
    if (o.syllable_gap > 0 && lp.tone_language) {
        const double need = static_cast<double>(o.syllable_gap);
        int n_syl = 0, n_add = 0, n_raise = 0;
        // 先收集全部音节起点（索引 = 该音节第一个音素在 segs 里的位置）
        std::vector<size_t> starts;
        for (size_t i = 0; i < segs.size(); i++) {
            if (segs[i].is_pause || segs[i].tok.type != 2) continue;
            size_t on = i;  // 向前吞掉声母串
            while (on > 0) {
                const Seg& q = segs[on - 1];
                if (q.is_pause || q.tok.type == 2) break;
                on--;
            }
            starts.push_back(on);
            n_syl++;
        }
        // 从后往前改，插入不会打乱还没处理的索引
        for (size_t k = starts.size(); k-- > 0;) {
            const size_t on = starts[k];
            if (on == 0) continue;  // 整句第一个音节，前面没有东西
            Seg& prev = segs[on - 1];
            if (prev.is_pause) {
                // 已有停顿（`_|` 或标点）：只抬不压，标点停顿不该被缩短
                if (prev.dur_ms < need) {
                    prev.dur_ms = need;
                    n_raise++;
                }
            } else {
                Seg p;
                p.tok.code = 23;      // 与 `_|` 同类，CSV 里能认出来
                p.tok.name = "|";     // 用 `|` 区别于 espeak 自己给的 `_|`
                p.tok.type = 0;
                p.tok.std_length = 1;
                p.is_pause = true;
                p.dur_ms = need;
                segs.insert(segs.begin() + static_cast<long>(on), p);
                n_add++;
            }
        }
        if (n_syl > 0)
            std::printf("syllable-gap: %d ms  音节 %d 个  新插 %d 处  抬高已有停顿 %d 处\n",
                        o.syllable_gap, n_syl, n_add, n_raise);
    }

    // ★ 相邻静音段合并，太短的丢掉。
    //   原来每个 `_|`（词边界）都单独成段，一段只有 2 ms（88 采样，远不到一个 F0 周期），
    //   wavcheck 量到 −240 dB 的"空段"，又拿它和下一段比"必须不同"→ 假失败。
    //   espeak 自己也是把连续的短停顿累加进同一个 DoPause 的。
    {
        std::vector<Seg> merged;
        merged.reserve(segs.size());
        for (const Seg& s : segs) {
            if (s.is_pause && !merged.empty() && merged.back().is_pause) {
                merged.back().dur_ms += s.dur_ms;
                merged.back().tok.is_clause = merged.back().tok.is_clause || s.tok.is_clause;
                continue;
            }
            merged.push_back(s);
        }
        segs.clear();
        for (const Seg& s : merged) {
            if (s.is_pause && s.dur_ms < 15.0) continue;  // 短于一个 F0 周期，听不出来
            segs.push_back(s);
        }
        if (segs.empty()) {
            std::fprintf(stderr, "error: nothing to synthesize after pause merge\n");
            return 1;
        }
    }

    // ── 音高：三条分支（intonation.c:962-972）────────────────────────────
    //   tone_language(cm) → CalcPitches_Tone：Tone() 的 min/max + Tone 的 pitch 包络
    //   否则               → CalcPitches：intonations 表 + prehead/body/nucleus/tail
    if (!data.LoadIntonations(o.data_dir))
        std::fprintf(stderr,
                     "  warn: cannot read %s/intonations -> falling back to a flat contour\n",
                     o.data_dir.c_str());
    if (lp.tone_language)
        ApplyTonesCmn(&segs, data, lp, table);
    else
        ApplyPitchesSyllable(&segs, data, lp, table_name);

    // 展开成 F0：每段一条 128 点包络（espeak 的 pitch 单位 → Hz）
    for (size_t i = 0; i < segs.size(); i++) {
        Seg& s = segs[i];
        if (s.is_pause) {
            s.f0_start = s.f0_end = (i > 0) ? segs[i - 1].f0_end : o.f0_base;
            continue;
        }
        if (s.env.size() != espk::kEnvLen) {
            s.env.assign(BuiltinEnv(0), BuiltinEnv(0) + espk::kEnvLen);
            s.p1 = 55;
            s.p2 = 55;
        }
        // 打印用的段首/段尾：包络第 0 点与第 127 点（fall 包络是 255→0，
        // 所以"段首高、段尾低"要按包络算，不能直接用 p1/p2）
        s.f0_start = HzAt(s, 0.0);
        s.f0_end = HzAt(s, 1.0);
    }

    // ── 写出 VGM + CSV ───────────────────────────────────────────────────
    VgmWriter vgm(o.chip, o.chip_clock);
    WritePatch(&vgm, o.chip, o.chip_clock);
    if (o.music) WritePatchOpl3Music(&vgm);

    std::string csv;
    csv.reserve(1 << 16);
    // 本文件实际搬几路共振峰：--channels 4 → F1..F4；8 → F1..F7（F7 是 7800 Hz，
    // 在 KC 天花板之上，实际有效 F1..F6）。
    // OPN 只有 ch3 的 4 个算子 ⇒ 硬上限 4；OPL 本实现也用 4（可扩到 9）。
    const int nband = (o.chip == Chip::kOpn) ? 4 : std::clamp(o.channels, 4, kMaxCh);
    // 最后三列：noise = 0 无噪声 / n>0 = ch7 噪声周期档 n−1；
    //           aux   = 0 无附加激励 / n>0 = 本段辅音复用这批 CSM 载波
    //                   （--cons csm），值是段内各路 TL 中位数 + 1；
    //           nch   = 本文件用了几路共振峰（4 或 8），自检据此决定判几路。
    csv += CsvHeader(nband);

    unsigned record_no = 0;
    unsigned phoneme_id = 0;
    int opl_last_na = -1;   // OPL 的 Timer A 需要"先停再启"才能换周期，见 EmitTimerA
    // OPL3 的 BGM 轨（--music 且 --chip opl3）：证明语音只占 ch0..3、
    // bank 1 的 ch9 仍能独立发声。其余芯片为空对象，零开销。
    Music music;
    music.on = (o.chip == Chip::kOpl3 && o.music);
    // 一个 CSM 周期的"等待"，同时负责 OPL3 的重触发与 BGM 的插入。
    // 其余芯片就是裸 Wait —— 分发放在这里，避免在每个调用点写 if。
    auto wait_period = [&](const uint8_t* kc, bool silent, uint32_t per) {
        if (o.chip == Chip::kOpl3)
            EmitOpl3Cycle(&vgm, nband, kc, silent, per, music.on ? &music : nullptr);
        else if (music.on)
            WaitWithMusic(&vgm, &music, per);
        else
            vgm.Wait(per);
    };
    for (size_t seg_ix = 0; seg_ix < segs.size(); seg_ix++) {
        const Seg& s = segs[seg_ix];
        const Token& t = s.tok;

        // ── 静音段：词间空隙与标点停顿 ────────────────────────────────────
        // 做法就是"全部 TL 全 0x7F + 关噪声"，芯片只留 Timer A 在跑（CSM 仍在
        // 键控、但所有载波都被 TL 关掉），所以是真正的静音，且不额外增加状态。
        if (s.is_pause) {
            const double f0 = s.f0_start;
            const uint16_t idx = TimerAIndex(f0);
            const uint32_t n_rec =
                static_cast<uint32_t>(std::max(1.0, std::round(s.dur_ms / 1000.0 * f0)));
            // v3 定稿的静音写法：先关噪声（仅 OPM），再无条件发一对 `0x7F 0x7F`
            // 哑写（`--cons csm` 下也带，所以不能收进 EmitNoiseOff）。
            if (o.noise) vgm.Reg(0x0F, 0x00);
            if (o.chip == Chip::kOpm) vgm.Reg(0x7F, 0x7F);
            int tl0[kMaxCh];
            uint8_t kc0[kMaxCh];
            double hz0[kMaxCh];
            for (int z = 0; z < kMaxCh; z++) {
                tl0[z] = 127;
                kc0[z] = 0x00;
                hz0[z] = 0.0;
            }
            for (uint32_t k = 0; k < n_rec; k++) {
                EmitTimerA(&vgm, o.chip, o.chip_clock, f0, k + 1 == n_rec, &opl_last_na);
                EmitCarriers(&vgm, o.chip, o.chip_clock, hz0, tl0, kc0, nband, true);
                const uint32_t per = PeriodSamples(f0);
                csv += CsvLine(record_no, phoneme_id, t.code, 0u, 0u, 0, tl0, kc0, nband, idx, f0,
                               static_cast<unsigned>(vgm.samples()), per,
                               (k + 1 == n_rec) ? 1 : 0, 0, 0,
                               o.chip == Chip::kOpm ? nullptr : hz0);
                wait_period(kc0, true, per);
                record_no++;
            }
            phoneme_id++;
            continue;
        }

        // ★ espeak-ng 的擦音与塞音用 **录好的 WAV 采样**（不是共振峰帧），本工具
        //   拿不到那些波形，就一律改用 ch7 噪声发生器近似：有 FMT 帧的段走 4 路
        //   共振峰，没 FMT 帧的非元音段走噪声。两类在 CSV 的 attr 列分开标（1=含噪声），
        //   wavcheck 对噪声段不判 Timer A 周期性。
        const bool wav_only = s.wav_only;
        const bool fric = espk::IsFricative(t.type) || wav_only;
        // 浊擦音（type 7，如 zh 的 s.）在 espeak 里是"WAV + 15% 嗓音"混音，
        // 不是满幅共振峰（wavegen.c:1142 amplitude_v = amplitude*consonant_ampv*15/100）
        const bool voiced_fric = (t.type == 7);

        // 前置 prepause：先出一段静音，再从下一个音素起声
        if (s.gap_ms > 0.5) {
            // 直接按静音段的写法输出到 vgm/csv
            const uint16_t gidx = TimerAIndex(s.f0_start);
            const uint32_t gn = static_cast<uint32_t>(
                std::max(1.0, std::round(s.gap_ms / 1000.0 * s.f0_start)));
            // 同上：v3 定稿的静音写法，`0x7F 0x7F` 与噪声开关无关。
            if (o.noise) vgm.Reg(0x0F, 0x00);
            if (o.chip == Chip::kOpm) vgm.Reg(0x7F, 0x7F);
            int tl0[kMaxCh];
            uint8_t kc0[kMaxCh];
            double hz0[kMaxCh];
            for (int z = 0; z < kMaxCh; z++) {
                tl0[z] = 127;
                kc0[z] = 0x00;
                hz0[z] = 0.0;
            }
            for (uint32_t k = 0; k < gn; k++) {
                EmitTimerA(&vgm, o.chip, o.chip_clock, s.f0_start, k + 1 == gn, &opl_last_na);
                EmitCarriers(&vgm, o.chip, o.chip_clock, hz0, tl0, kc0, nband, true);
                const uint32_t per = PeriodSamples(s.f0_start);
                csv += CsvLine(record_no, phoneme_id, 0, 0u, 0u, 0, tl0, kc0, nband, gidx,
                               s.f0_start, static_cast<unsigned>(vgm.samples()), per,
                               (k + 1 == gn) ? 1 : 0, 0, 0,
                               o.chip == Chip::kOpm ? nullptr : hz0);
                wait_period(kc0, true, per);
                record_no++;
            }
            // ★ 静音空隙要单独成组：否则 wavcheck 会把"空隙 + 后面的音素"当成同一段，
            //   取中位记录的 TL（全是 127）判成"静音块"，却又量到后面音素的能量
            //   （ja_sentence 的 −34.9 dBFS 就是这么来的假失败）。
            phoneme_id++;
        }

        const double f0_avg = 0.5 * (s.f0_start + s.f0_end);
        uint32_t n_rec = static_cast<uint32_t>(
            std::max(1.0, std::round(s.dur_ms / 1000.0 * f0_avg)));

        std::printf("  seg %-4s type=%-9s %5.0f ms  %3u rec  F0 %.0f→%.0f Hz  frames=%zu%s\n",
                    t.name.c_str(), espk::TypeName(t.type), s.dur_ms, n_rec, s.f0_start,
                    s.f0_end, s.frames.size(),
                    wav_only ? (o.cons_csm ? "  (WAV -> 4ch CSM carriers)" : "  (WAV -> noise)")
                             : "");

        const int noise_period = NoisePeriodFor(t.name);
        if (o.noise && fric) {
            EmitNoisePeriod(&vgm, o.chip, noise_period);
        } else if (o.noise) {
            EmitNoiseOff(&vgm, o.chip);
        }

        // 擦音的绝对电平（RMS 口径，与元音同口径比较）：
        //   espeak 的擦音 WAV 乘完增益链（×1.348）之后 rms 约 −27…−33 dBFS，
        //   而 **espeak 自己的元音** rms 约 −13 dBFS ⇒ 擦音比元音低 14…20 dB。
        //   ★ 我们的元音落在 −22…−29 dBFS（实测中位 ≈ −24），比 espeak 低约 11 dB
        //     —— 因为 CSM 只搬 F1..F4 四路载波，拿不到 espeak 那 8 个峰的完整谐波和。
        //   ★ 两档修正量必须**解耦**（v4 起）：
        //     - CSM 辅音（--cons csm）：仍按"我们的元音比 espeak 低 11 dB"下移 11 dB，
        //       这样它与元音的比值和 espeak 里一致。
        //     - ch7 噪声（--cons noise）：听感反馈"噪音音量太大，应该整体减半"。
        //       减半 = −6 dB，在原来的 −11 dB 之上再叠 6 dB ⇒ −17 dB。
        //       噪声是宽带能量，主观响度远高于同 dBFS 的四路纯音，所以它要比
        //       CSM 辅音更轻才对；解耦之后两条路各自可调，不再互相牵制。
        constexpr double kCsmTrimDb = -11.0;    // CSM 载波辅音（与元音同口径）
        constexpr double kNoiseTrimDb = -17.0;  // ch7 噪声（元音 −11 dB 后再减半）
        // ★ OPN/OPL 只有 4 路载波（OPM 是 4 或 8），辅助音素本来就比元音轻，
        //   再按 OPM 的兜底 -42 会掉到自检的 -60 dBFS 门槛之下。按"少 4 路"
        //   补偿 3 dB（一路约 0.75 dB×4，取整）。
        const double kWideTrimDb = (o.chip == Chip::kOpm) ? 0.0 : 3.0;
        double csm_dbfs = s.wav_dbfs + kCsmTrimDb + kWideTrimDb;
        if (s.wav_dbfs <= -60.0) csm_dbfs = -42.0 + kWideTrimDb;  // 测不到 WAV 时
        double noise_dbfs = s.wav_dbfs + kNoiseTrimDb;
        if (s.wav_dbfs <= -60.0) noise_dbfs = -48.0;  // 测不到 WAV 时：比元音低 ~23 dB

        // 无噪声辅音（--cons csm）：这同一批 CSM 载波改由 WAV 谱决定，
        // 按 ROM 的做法给每一路分配"谱倾斜"，并在段尾向元音的共振峰滑过去。
        const CsmPlan csm_plan =
            (o.cons_csm && fric) ? CsmPlanFor(s.band, csm_dbfs, nband) : CsmPlan{};
        if (o.cons_csm && fric && !csm_plan.ok)
            std::fprintf(stderr,
                         "  warn: %s has no usable WAV spectrum (e10 %.0f e50 %.0f e90 %.0f\n"
                         "        ok %d) -> falls back to silence\n",
                         t.name.c_str(), s.band.e10, s.band.e50, s.band.e90, s.band.ok ? 1 : 0);

        // 滑音目标：**下一个发声音素**的第一帧共振峰（跳过 0 ms 的边界伪段）。
        // espeak 的擦音后面一定接元音，所以这个目标几乎总是元音的第一帧；
        // 拿不到就退化成"原地不动"（glide_target 全 0）。
        double glide_target[kMaxCh] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (size_t nx = seg_ix + 1; nx < segs.size(); nx++) {
            if (segs[nx].is_pause) {
                if (segs[nx].dur_ms >= 1.0) break;  // 真停顿：不该跨过去滑音
                continue;
            }
            if (segs[nx].frames.empty()) break;
            const FrameSample f0s = SampleFrames(segs[nx].frames, 0.0);
            for (int z = 0; z < nband; z++) {
                glide_target[z] = FrameFreq(f0s, z);
                if (g_voice) g_voice->ScaleFormant(o.pitch_param, z, &glide_target[z], nullptr);
            }
            break;
        }

        for (uint32_t k = 0; k < n_rec; k++) {
            const double u = (n_rec > 1) ? static_cast<double>(k) / (n_rec - 1) : 0.0;
            // 音高：espeak 的 128 点包络（0..255 pitch 单位）→ Hz
            const double f0 = HzAt(s, u);
            const uint16_t idx = TimerAIndex(f0);

            int tl[kMaxCh];
            uint8_t kc[kMaxCh];
            double rec_hz[kMaxCh];   // kc 编码实际代表的频率（CSV 的 f*_hz 列）
            for (int z = 0; z < kMaxCh; z++) {
                tl[z] = 127;
                kc[z] = 0x40;
                rec_hz[z] = 0.0;
            }
            int frame_ix = 0;
            if (!s.frames.empty()) {
                // ★ 帧间线性插值（espeak 在 wavegen.c:753 每 64 样本推进一次，
                //   所以关键帧之间是斜坡而不是台阶），再把 rms 作为整体包络加到 TL 上。
                const FrameSample fs = SampleFrames(s.frames, u);
                double rms_peak = 0;
                for (const auto& f : s.frames)
                    if (f.rms > rms_peak) rms_peak = f.rms;
                const int rms_off = RmsToTlOffset(fs.rms, rms_peak);
                for (int z = 0; z < nband; z++) {
                    double hz = FrameFreq(fs, z);
                    double hgt = fs.fheight[z];
                    // ★ 声音角色的共振峰缩放（voices.c 的 `formant` 行）：
                    //   freq 全乘 freq_x256/256（再加 freqadd），height 乘 height_x256/256。
                    //   女声变体把 F1..F3 抬 10~35%、F4 以上降一点，这就是"音色不同"的
                    //   主要来源。不做这一步，所有变体听起来都还是同一个低沉男声。
                    if (g_voice) g_voice->ScaleFormant(o.pitch_param, z, &hz, &hgt);
                    // ★ CSM 的谱只有 F0 的谐波，没有任何能量落在 F0 以下。
                    //   espeak 的某些辅音（如 en 的 /t/）F1 只有 116 Hz，比 F0 还低，
                    //   直接映射过去就是"共振峰在基频之下"，整段几乎无声。
                    //   所以把低于 1.25·F0 的共振峰抬到 1.25·F0（合成器常规做法）。
                    if (hz > 0 && hz < 1.25 * f0) hz = 1.25 * f0;
                    // ★ 超过 KC 天花板（oct 7 B ≈ 4190 Hz）的峰直接**丢掉**，不夹到上限：
                    //   夹上去会把 F6/F7/7800 三段能量全堆在 4.19 kHz 上，几个"一模一样
                    //   的高音"互相拍频，整段的周期性被破坏（实测 /s./ 相关 0.5）。
                    //   丢掉它们只是"听不到那点空气感"，其余各路完全不受影响。
                    if (hz >= ChipCeilingHz(o.chip, o.chip_clock) || hz < 60.0 || hgt <= 0.5) {
                        tl[z] = 127;
                        continue;
                    }
                    const CarrierCode cc = EncodeCarrier(o.chip, o.chip_clock, hz);
                    if (!cc.ok) {
                        tl[z] = 127;
                        continue;
                    }
                    kc[z] = cc.reg;
                    rec_hz[z] = cc.hz;
                    const int g = o.formant_gain + (voiced_fric ? 18 : 0) + rms_off;
                    tl[z] = HeightToTl(static_cast<int>(std::lround(hgt)), g);
                }
                // 帧序号仅用于 CSV 溯源
                int total = 0;
                for (const auto& f : s.frames) total += f.length;
                const double pos = u * std::max(1, total);
                int acc = 0;
                for (size_t fi = 0; fi < s.frames.size(); fi++) {
                    acc += s.frames[fi].length;
                    frame_ix = static_cast<int>(fi);
                    if (acc >= pos) break;
                }
            }

            if (o.noise && fric) {
                // 噪声的绝对电平由 WAV 峰值决定（espeak 里擦音就只有这么响），
                // 段内再按这条音素自己的 rms 曲线做包络（相对它的最大 rms）。
                double dbfs = noise_dbfs;
                if (!s.frames.empty()) {
                    const double r = SampleFrames(s.frames, u).rms;
                    double peak = 0;
                    for (const auto& f : s.frames)
                        if (f.rms > peak) peak = f.rms;
                    if (r > 0.5 && peak > 0.5) {
                        double ratio = std::clamp(r / peak, 0.3, 1.0);
                        dbfs += 20.0 * std::log10(ratio);
                    }
                }
                EmitNoiseLevel(&vgm, o.chip, static_cast<uint8_t>(NoiseTlForLevel(dbfs)));
            }

            // --cons csm：载波改由 WAV 谱决定（KC 换中心，TL 带谱倾斜），
            // 并且后段向下一段的共振峰滑过去 —— 这是 ROM 咬字清楚的来源
            // （docs/CX5M-CONSONANT-RECIPE.md §4/§5 的 locus 特征）。
            uint8_t aux_now = 0;
            if (csm_plan.ok) {
                // 尾 40% 做滑音：KC 从谱中心滑向后接元音的第一帧共振峰。
                const double glide = 0.40;
                const double v = (u > 1.0 - glide) ? (u - (1.0 - glide)) / glide : 0.0;
                for (int z = 0; z < csm_plan.n; z++) {
                    double hz = csm_plan.hz[z];
                    if (hz <= 0.0) {
                        tl[z] = 127;
                        continue;
                    }
                    if (v > 0.0 && glide_target[z] > 0.0)
                        hz += (glide_target[z] - hz) * v;
                    if (hz > 0.0 && hz < 1.25 * f0) hz = 1.25 * f0;
                    const CarrierCode cc = EncodeCarrier(o.chip, o.chip_clock, hz);
                    if (!cc.ok) {
                        tl[z] = 127;
                        continue;
                    }
                    kc[z] = cc.reg;
                    rec_hz[z] = cc.hz;
                    tl[z] = csm_plan.tl[z];
                }
                if (!s.frames.empty()) {
                    const double r = SampleFrames(s.frames, u).rms;
                    double peak = 0;
                    for (const auto& f : s.frames)
                        if (f.rms > peak) peak = f.rms;
                    if (r > 0.5 && peak > 0.5) {
                        const int off = static_cast<int>(std::lround(
                            20.0 * std::log10(std::clamp(r / peak, 0.3, 1.0)) / 0.7526));
                        for (int z = 0; z < csm_plan.n; z++)
                            tl[z] = std::clamp(tl[z] - off, 0, 127);
                    }
                }
                // aux = 本段各路 TL 的中位数 + 1（0 = 无附加激励，>0 表示复用载波）
                int live_n = 0, sum = 0;
                for (int z = 0; z < csm_plan.n; z++)
                    if (tl[z] < 127) {
                        sum += tl[z];
                        live_n++;
                    }
                const int med = live_n > 0 ? sum / live_n : 127;
                aux_now = static_cast<uint8_t>(std::clamp(med + 1, 0, 127));
            }

            EmitTimerA(&vgm, o.chip, o.chip_clock, f0, k + 1 == n_rec, &opl_last_na);
            {
                double hzbuf[kMaxCh];
                for (int z = 0; z < kMaxCh; z++) hzbuf[z] = 0.0;
                // 载波频率：OPM 用 kc[]，OPN/OPL 用 hz[]。为了让三条路径共用
                // 同一个 EmitCarriers，这里把 kc 反算回该芯片的 Hz 表示。
                for (int z = 0; z < nband; z++) {
                    if (o.chip == Chip::kOpm) {
                        hzbuf[z] = KcToHz(kc[z]);
                    } else {
                        hzbuf[z] = rec_hz[z];
                    }
                }
                EmitCarriers(&vgm, o.chip, o.chip_clock, hzbuf, tl, kc, nband, false);
            }

            const uint32_t per = PeriodSamples(f0);
            csv += CsvLine(record_no, phoneme_id, t.code, 0u, 0u, frame_ix, tl, kc, nband, idx,
                           f0, static_cast<unsigned>(vgm.samples()), per, (k + 1 == n_rec) ? 1 : 0,
                           (o.noise && fric) ? (noise_period + 1) : 0, aux_now,
                           o.chip == Chip::kOpm ? nullptr : rec_hz);
            // OPL3 的静音记录（TL 全 127）也要 key-off 再 key-on：那正是"周期起点"。
            bool rec_silent = true;
            for (int z = 0; z < nband; z++)
                if (tl[z] != 127) rec_silent = false;
            // ★ 但全静音的记录**不重触发**：OPL 的 TL 只有 47 dB 行程（0x3F 不是
            //   真静音，实测 −47 dBFS），重触发会让两个算子同相位叠加、再响 6 dB
            //   （实测 −43.5 dBFS，撞上自检的 −40 门槛）。只 key-off 就停在
            //   −49 dBFS，与停顿段的行为一致。
            wait_period(kc, rec_silent, per);
            record_no++;
        }
        phoneme_id++;
    }

    WriteTeardown(&vgm, o.chip);

    std::string out = o.out.empty() ? "out/espeak/speech.vgm" : o.out;
    // 文件名带朗读文本（默认开，--no-tag 关）：out/a.vgm → out/a_你好世界.vgm
    if (o.tag_name) {
        const std::string spoken = !o.text.empty() ? o.text : o.phonemes;
        const std::string tag = PathSafeTag(spoken);
        if (!tag.empty()) {
            const size_t slash = out.find_last_of("/\\");
            const size_t dot = out.find_last_of('.');
            if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
                out = out.substr(0, dot) + "_" + tag + out.substr(dot);
            } else {
                out += "_" + tag;
            }
        }
    }
    std::vector<uint8_t> bytes = vgm.Finish();
    if (!WriteFile(out, bytes)) return 1;

    std::string csv_path = out;
    size_t dot = csv_path.find_last_of('.');
    if (dot != std::string::npos) csv_path = csv_path.substr(0, dot);
    csv_path += ".csv";
    FILE* f = utf8::Fopen(csv_path, "wb");
    if (f) {
        std::fwrite(csv.data(), 1, csv.size(), f);
        std::fclose(f);
    }

    std::printf("vgm = %s  (%zu bytes, %u samples, %.2f s)\n", out.c_str(), bytes.size(),
                vgm.samples(), vgm.samples() / static_cast<double>(kSampleRate));
    std::printf("csv = %s  (%u records)\n", csv_path.c_str(), record_no);

    // ── 试听 WAV + 自检（都在进程内）──────────────────────────────────────
    if (o.wav || o.check) {
        std::string perr;
        // ★ libvgm 的 fmopl 不给 OPL 定时器计时（T[0] 只被赋值、从不递减），
        //   所以 YM3812 的 CSM 在 libvgm 里恒静音 —— 必须走 ymfm。
        //   YM2203 两条路都行，但统一走 ymfm 保证自检与 csm2203 同一口径。
        const std::vector<int16_t> pcm = (o.chip == Chip::kOpm)
                                             ? speech::RenderVgm(bytes, kSampleRate, &perr)
                                             : speech::RenderVgmYmfm(bytes, kSampleRate, &perr);
        if (pcm.empty()) {
            std::fprintf(stderr, "error: render failed: %s\n", perr.c_str());
            if (o.check) return 1;
        } else {
            std::string wav_path = out;
            size_t d2 = wav_path.find_last_of('.');
            if (d2 != std::string::npos) wav_path = wav_path.substr(0, d2);
            wav_path += ".wav";
            if (!speech::WriteWav16Stereo(wav_path, pcm, kSampleRate)) {
                std::fprintf(stderr, "error: cannot write %s\n", wav_path.c_str());
                if (o.check) return 1;
            } else {
                std::printf("wav = %s  (%zu frames, %.2f s)\n", wav_path.c_str(),
                            pcm.size() / 2, pcm.size() / 2.0 / kSampleRate);
            }
            if (o.check) {
                speech::Wav w;
                std::string rerr;
                if (!speech::ReadWav(wav_path, &w, &rerr)) {
                    std::fprintf(stderr, "error: %s\n", rerr.c_str());
                    return 1;
                }
                const std::vector<speech::CsvRow> rows = speech::ReadCsv(csv_path);
                const speech::CheckResult cr = speech::RunChecks(w, rows, o.music);
                std::printf("\n--- self check (%d checks) ---\n", cr.checks);
                std::fputs(cr.report.c_str(), stdout);
                if (cr.failures) {
                    std::fprintf(stderr, "check FAILED: %d of %d checks\n", cr.failures,
                                 cr.checks);
                    return 1;
                }
            }
        }
    }
    return 0;
}