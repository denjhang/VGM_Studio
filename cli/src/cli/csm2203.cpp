// csm2203 —— 把 CSM 共振峰合成套到 OPN 系（YM2203）与 OPL2（YM3812）上。
//
// 与 csm2vgm（CX5M/YM2151 的 ROM 音素重现）不同，本工具不读任何 ROM：
// 它直接把"元音 = 4 个共振峰"这个模型写成寄存器序列，用来验证两条新芯片路径。
// 结论与实测数据见 docs/CSM-OPN-OPL.md。
//
// 两条路径的硬约束（全部来自 refs/libvgm 与 cli/third_party/ymfm 的源码 + 实跑）：
//
//   YM2203 (OPN)
//     * CSM 只是 ch3 的一种"特殊模式"：0x27 bit6-7 == 10 (0x80..0xBF)，且必须 bit0
//       (load Timer A) 一起置位，否则 Timer A 不跑、CSM 永远不触发。
//     * 触发范围 = 仅 ch3 的 4 个算子 ⇒ ch1/ch2 仍可正常当音乐通道（本工具 --music）。
//     * ch3 特殊模式给 4 个算子各自一个 11 位 blk/fnum，所以一个算子 = 一条正弦
//       = 一个共振峰。算子与参数寄存器的对应不是 0,1,2,3 而是：
//         共振峰0 → 0x36/0x46/…（slot 索引 1）
//         共振峰1 → 0x32/0x42/…（slot 索引 0）
//         共振峰2 → 0x3A/0x4A/…（slot 索引 2）
//         共振峰3 → 0x3E/0x4E/…（slot 索引 3，走 ch3 自己的 fnum）
//       （fmopn.c:2387-2390 把 fc[1],fc[2],fc[0],ch.fc 映射到 SLOT1,SLOT2,SLOT3,SLOT4，
//        而 SLOT1..4 的索引是 0,2,1,3，两次置换叠加就是这个结果）
//     * 频率寄存器共用高字节暂存（SL3.fn_h），所以必须"高字节紧接低字节"。
//     * Timer A 周期 = 72*(1024-TA)/clock 秒（预分频 72 = opn_pres[2]*1，YM2203 复位值）。
//     * CSM 的 key-on 线与 KO 线在片内 OR：算子若被手动 key on 过，CSM 就管不到它。
//       所以 CSM 期间绝对不要写 0x28 到 ch3。
//
//   YM3812 (OPL2)
//     * CSM = 0x08 bit7，Timer A = 0x02，启动 = 0x04 的 bit0（bit7 必须为 0，
//       bit7=1 只是清 IRQ 标志、不启动定时器 —— 这是最容易踩的坑）。
//     * 触发范围 = **全片 9 通道**（ymfm: CSM_TRIGGER_MASK = ALL_CHANNELS）。
//       所以 CSM 一开，整颗芯片只能服务语音，不能再放 BGM。
//     * ★ 必须 AR=15 **且 KSR=1** 才出声：OPL 的瞬时起音判据是
//       effective_rate(AR) >= 62，KSR=0 时 AR=15 只到 60，而 CSM 的 key-off 在
//       key-on 后 1 个采样就来了 ⇒ 包络停在起音途中 ⇒ 无声。
//       libvgm 的 fmopl 没有这个门槛，但它的 OPL 定时器根本不跑，所以两条路都得
//       用 ymfm 回放（本工具的 --wav/--check 就走 ymfm）。
//     * Timer A 周期 = 288*(256-NA)/clock 秒（= 4*(256-NA) 个芯片采样 @ clock/72）。
//     * 算子寄存器偏移不是线性：ch0..2 → 0x00..0x02，ch3..5 → 0x08..0x0A，
//       ch6..8 → 0x10..0x12；载波 = 调制器偏移 + 3。
//
// 用法：
//   csm2203 --chip opn --say a,i,u,e,o -o out/csm-opn/opn_vowels.vgm
//   csm2203 --chip opn --say a --music -o out/csm-opn/opn_vowel_music.vgm
//   csm2203 --chip opl --say a,i,u --check -o out/csm-opn/opl_vowels.vgm
//   csm2203 --chip opn --check --wav        # 同时出 .wav 并跑自检

#define _USE_MATH_DEFINES
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "SpeechCheck.h"
#include "VgmRender.h"
#include "YmfmRender.h"

namespace {

constexpr uint32_t kSampleRate = 44100;
constexpr uint32_t kOpnClock = 3993600;    // YM2203 常见值（PC-88/98 与多数声卡）
constexpr uint32_t kOplClock = 3579545;    // OPL2 标准值
constexpr int kBand = 4;                   // 两条路径都搬 4 个共振峰

// ── 一条 CSM 记录（写进 CSV，供 SpeechCheck 对照）─────────────────────────
struct Record {
    unsigned phoneme = 0;
    unsigned char_code = 0;
    int tl[kBand] = {127, 127, 127, 127};
    uint8_t reg[kBand] = {0, 0, 0, 0};   // 频率寄存器的打包值（OPN: blk/fnum；OPL: block/fnum）
    double hz[kBand] = {0, 0, 0, 0};     // 该寄存器实际代表的频率
    unsigned start = 0;
    unsigned period = 0;
    double f0 = 0;
    int idx = 0;
};

// ── VGM 写出 ─────────────────────────────────────────────────────────────
class VgmWriter {
public:
    void Opn(uint8_t r, uint8_t v) {
        data_.push_back(0x55);
        data_.push_back(r);
        data_.push_back(v);
    }
    void Opl(uint8_t r, uint8_t v) {
        data_.push_back(0x5A);
        data_.push_back(r);
        data_.push_back(v);
    }

    void Wait(uint32_t n) {
        while (n > 0) {
            if (n <= 16) {
                data_.push_back(static_cast<uint8_t>(0x70 + (n - 1)));
                samples_ += n;
                n = 0;
            } else {
                const uint32_t step = n > 0xFFFF ? 0xFFFF : n;
                data_.push_back(0x61);
                data_.push_back(static_cast<uint8_t>(step & 0xFF));
                data_.push_back(static_cast<uint8_t>((step >> 8) & 0xFF));
                samples_ += step;
                n -= step;
            }
        }
    }

    uint32_t samples() const { return samples_; }

    std::vector<uint8_t> Finish(uint32_t ym2203_clock, uint32_t ym3812_clock) {
        data_.push_back(0x66);
        std::vector<uint8_t> out(0x80, 0);
        std::memcpy(out.data(), "Vgm ", 4);
        PutLE32(&out, 0x04, static_cast<uint32_t>(0x80 - 4 + data_.size()));
        PutLE32(&out, 0x08, 0x150);
        PutLE32(&out, 0x18, samples_);
        PutLE32(&out, 0x24, 60);
        PutLE32(&out, 0x44, ym2203_clock);
        PutLE32(&out, 0x50, ym3812_clock);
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
};

// ── 元音 → 4 个共振峰（Hz）。取 Peterson–Barney 男声的近似值。 ────────────
struct Vowel {
    char name;
    double f[5];   // f[0] 留空，用 f[1..4]
};

const Vowel kVowels[] = {
    {'a', {0, 730, 1090, 2440, 3400}},
    {'i', {0, 270, 2290, 3010, 3500}},
    {'u', {0, 300, 870, 2240, 3300}},
    {'e', {0, 530, 1840, 2480, 3500}},
    {'o', {0, 570, 840, 2410, 3300}},
    {'n', {0, 250, 1700, 2600, 3200}},   // /n/：鼻音，低 F1 + 高鼻共振峰
};

const Vowel* FindVowel(char c) {
    for (const Vowel& v : kVowels)
        if (v.name == c) return &v;
    return nullptr;
}

// 把共振峰吸附到最近的 F0 整数倍。CSM 的相位清零把波形强行变成 F0 周期的，
// 共振峰不在谐波上时能量会漏到相邻谐波（实测旁瓣只压到 −22 dB，吸附后 −49 dB），
// 吸附之后每个共振峰恰好占一个谐波，谱峰最干净也最响。
double SnapToHarmonic(double hz, double f0) {
    if (f0 < 1.0) return hz;
    const double k = std::max(1.0, std::round(hz / f0));
    return k * f0;
}

// ── YM2203 频率 → (block, fnum) ──────────────────────────────────────────
// 公式：f = rate * (((fnum*32*64) >> (7-block)) * MUL >> 1) / 2^24，rate = clock/72
//
// ★ 注意单调性：同一 block 内 f 随 fnum 增大；同一 fnum 下 block 越大 f 越大。
//   所以不能"从 blk=0 往下扫、遇到 f<=hz 就返回"——blk=0 的最大频率只有 ~54 Hz，
//   任何目标都会在 fnum=2047 处立即满足，结果所有共振峰都落到 54 Hz。
//   正确做法：先跳过最大频率仍不够的 block，再在能覆盖的 block 里二分。
double OpnPhaseHz(int blk, int fnum, uint32_t clock, int mul) {
    const int64_t incr = (((static_cast<int64_t>(fnum) * 32 * 64) >> (7 - blk)) * mul) >> 1;
    return (clock / 72.0) * static_cast<double>(incr) / (1 << 24);
}

bool OpnFnum(double hz, uint32_t clock, int mul, int* blk_out, int* fnum_out) {
    for (int blk = 7; blk >= 0; blk--) {
        if (OpnPhaseHz(blk, 0, clock, mul) > hz) continue;   // 这个 block 整体太高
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

// ── YM3812 频率 → (block, fnum) ──────────────────────────────────────────
// 公式：f = (clock/72) * fnum * 2^block / 2^20
bool OplFnum(double hz, uint32_t clock, int* blk_out, int* fnum_out) {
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

// ── YM2203 一个共振峰的参数寄存器基址 ────────────────────────────────────
// 寄存器低 2 位 = 通道。ch3 是 2。算子槽位（slot 索引）→ 低 4 位的 (slot<<2)。
constexpr int kOpnFormantSlot[kBand] = {1, 0, 2, 3};   // 见文件头注释

// ch3 特殊模式的频率寄存器：先高字节、后低字节（共用暂存）
constexpr uint8_t kOpnFnHi[kBand] = {0xAC, 0xAD, 0xAE, 0xA6};
constexpr uint8_t kOpnFnLo[kBand] = {0xA8, 0xA9, 0xAA, 0xA2};

struct Options {
    std::string chip = "opn";
    std::string say = "a,i,u,e,o";
    double f0 = 110.0;
    double sec_per_vowel = 0.40;
    int rr = 0;              // 0 = 不衰减（共振峰撑满整个 F0 周期）
    // F1 的 TL；往后每个共振峰 +step。两者都是 7 位/6 位线性刻度，每单位约 0.75 dB。
    // ★ 默认值按实测峰值定的（见下），-1 表示"按芯片取默认"：
    //   OPN：tl_base 6 → 单语音峰值 −8.7 dBFS，叠 --music 后 −4.2 dBFS，还有 4 dB 余量；
    //   OPL：tl_base 2 → 峰值 −11.7 dBFS。OPL 比 OPN 低是因为 ymfm 的 YM3812 输出要过
    //        YM3014 的 mantissa/exponent 往返（`roundtrip_fp`），量化后幅度本来就小。
    int tl_base = -1;
    int tl_step = 4;
    bool snap = true;
    bool music = false;      // YM2203：在 ch1 上叠一条 440 Hz 长音
    uint32_t opn_clock = kOpnClock;
    uint32_t opl_clock = kOplClock;
    bool wav = false;
    bool check = false;
    // --render libvgm：用 libvgm 的 VGMPlayer 渲染（只有 YM2203 能出声，用来做
    // 与 ymfm 的交叉验证；OPL2 在 libvgm 里恒静音，见 docs/CSM-OPN-OPL.md §3.2）。
    bool render_libvgm = false;
    // --crosscheck：同时用 ymfm 与 libvgm 渲染同一份 VGM，逐段比对最强谐波。
    // YM2203 两份必须一致（两套独立实现）；OPL2 则必须"ymfm 有声 / libvgm 静音"。
    bool crosscheck = false;
    std::string out = "out/csm-opn/csm.vgm";
};

// ── YM2203 路径 ──────────────────────────────────────────────────────────
void WriteOpnPatch(VgmWriter* v, const Options& o) {
    // ch1/ch2 全部算子静音（TL 拉满），AR=31 免得残留
    for (int slot = 0; slot < 4; slot++) {
        for (int ch = 0; ch <= 1; ch++) {
            const uint8_t base = static_cast<uint8_t>(0x30 + slot * 4 + ch);
            v->Opn(base + 0x00, 0x01);
            v->Opn(base + 0x10, 0x7F);
            v->Opn(base + 0x20, 0x1F);
            v->Opn(base + 0x30, 0x00);
            v->Opn(base + 0x40, 0x00);
            v->Opn(base + 0x50, 0x0F);
            v->Opn(base + 0x60, 0x00);
        }
    }

    // ch3 的 4 个算子：MUL=1（纯正弦）、AR=31（CSM 必需）、DR=0、SR=0、SL=0、RR=参数
    for (int fm = 0; fm < kBand; fm++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + kOpnFormantSlot[fm] * 4 + 2);
        v->Opn(base + 0x00, 0x01);                              // DT=0, MUL=1
        v->Opn(base + 0x10,
               static_cast<uint8_t>(std::min(127, o.tl_base + o.tl_step * fm)));  // TL
        v->Opn(base + 0x20, 0x1F);                              // KS=0, AR=31
        v->Opn(base + 0x30, 0x00);                              // AM off, DR=0
        v->Opn(base + 0x40, 0x00);                              // SR=0
        v->Opn(base + 0x50, static_cast<uint8_t>(o.rr & 0x0F)); // SL=0, RR
        v->Opn(base + 0x60, 0x00);                              // SSG-EG off
    }

    v->Opn(0xB2, 0x07);   // ch3：ALG=7，4 算子并联相加
}

// 写一个元音的 4 个频率，并把"应然寄存器值"记进 rec。
void WriteOpnVowelFreqs(VgmWriter* v, const Options& o, const Vowel& vw, Record* rec) {
    for (int fm = 0; fm < kBand; fm++) {
        double hz = vw.f[fm + 1];
        if (o.snap) hz = SnapToHarmonic(hz, o.f0);
        int blk = 0, fnum = 0;
        if (!OpnFnum(hz, o.opn_clock, 1, &blk, &fnum)) {
            std::fprintf(stderr, "warn: YM2203 cannot reach %.1f Hz\n", hz);
            rec->hz[fm] = 0.0;
            rec->reg[fm] = 0;
            continue;
        }
        // 高字节必须紧接低字节：libvgm/ymfm 都用一个共享暂存存 block
        v->Opn(kOpnFnHi[fm], static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7)));
        v->Opn(kOpnFnLo[fm], static_cast<uint8_t>(fnum & 0xFF));
        rec->reg[fm] = static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7));
        rec->hz[fm] = OpnPhaseHz(blk, fnum, o.opn_clock, 1);
    }
    rec->tl[0] = std::min(127, o.tl_base);
    rec->tl[1] = std::min(127, o.tl_base + o.tl_step);
    rec->tl[2] = std::min(127, o.tl_base + o.tl_step * 2);
    rec->tl[3] = std::min(127, o.tl_base + o.tl_step * 3);
}

void SetupOpnMusic(VgmWriter* v, const Options& o) {
    // ch1 上放一个 440 Hz 长音（载波出声、其余算子静音、ALG=7 并联）
    const uint8_t ch = 1;
    for (int slot = 0; slot < 4; slot++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + slot * 4 + ch);
        v->Opn(base + 0x10, slot == 2 ? 0x00 : 0x7F);   // slot 索引 2 = SLOT2（ch1 的载波）
    }
    v->Opn(0xB1, 0x07);
    int blk = 0, fnum = 0;
    OpnFnum(440.0, o.opn_clock, 1, &blk, &fnum);
    v->Opn(0xA5, static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7)));
    v->Opn(0xA1, static_cast<uint8_t>(fnum & 0xFF));
    v->Opn(0x28, 0xF1);   // key on ch1（高 4 位算子掩码 + 低 2 位通道号）
}

int BuildOpn(const Options& o, VgmWriter* v, const std::vector<char>& seq,
             std::vector<Record>* out_rec, double* f0_actual) {
    WriteOpnPatch(v, o);
    if (o.music) SetupOpnMusic(v, o);

    // Timer A：周期 = 72*(1024-TA)/clock
    int ta = static_cast<int>(std::lround(1024.0 - (o.opn_clock / 72.0) / o.f0));
    ta = std::max(0, std::min(1023, ta));
    v->Opn(0x24, static_cast<uint8_t>((ta >> 2) & 0xFF));
    v->Opn(0x25, static_cast<uint8_t>(ta & 0x03));
    const double period_s = 72.0 * (1024 - ta) / o.opn_clock;
    *f0_actual = 1.0 / period_s;
    const int idx_reg = 1024 - ta;   // CSV 的 timerA_index 列（追溯用）

    const uint32_t seg = static_cast<uint32_t>(std::lround(kSampleRate * o.sec_per_vowel));
    const uint32_t per = std::max(1u, static_cast<uint32_t>(std::lround(kSampleRate * period_s)));
    const uint32_t n_rec = std::max(1u, (seg + per / 2) / per);

    // 第一个元音的共振峰先写好，再开 CSM（CSM 一开就是立刻触发）
    const Vowel* first = FindVowel(seq.empty() ? 'a' : seq[0]);
    if (!first) first = &kVowels[0];

    unsigned phoneme = 0;
    for (size_t i = 0; i < seq.size(); i++) {
        const Vowel* vw = FindVowel(seq[i]);
        if (!vw) {
            std::fprintf(stderr, "warn: unknown vowel '%c', skipped\n", seq[i]);
            continue;
        }
        Record rec;
        rec.phoneme = phoneme++;
        rec.char_code = static_cast<unsigned>(static_cast<unsigned char>(vw->name));
        WriteOpnVowelFreqs(v, o, *vw, &rec);
        if (i == 0) v->Opn(0x27, 0x81);   // ★ CSM(bit7) + load Timer A(bit0)

        rec.f0 = *f0_actual;
        rec.period = per;
        rec.idx = idx_reg;
        for (uint32_t k = 0; k < n_rec; k++) {
            Record r = rec;
            r.start = v->samples();
            out_rec->push_back(r);
            v->Wait(per);
        }
        // 补齐到名义段长（避免舍入误差累积）
        const uint32_t written = n_rec * per;
        if (seg > written) v->Wait(seg - written);
    }

    // 收尾：关 CSM，把 ch3 的 TL 拉满静音
    v->Opn(0x27, 0x40);
    for (int fm = 0; fm < kBand; fm++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + kOpnFormantSlot[fm] * 4 + 2);
        v->Opn(base + 0x10, 0x7F);
    }
    v->Wait(2048);
    std::printf("opn: Timer A TA=%d  period=%.1f us  F0=%.1f Hz  (%u records/vowel)\n", ta,
                period_s * 1e6, *f0_actual, n_rec);
    return 0;
}

// ── YM3812 路径 ──────────────────────────────────────────────────────────
// 9 通道各用载波当一条正弦；调制器 TL 拉满。通道 0..3 承载 4 个共振峰。
// ★ KSR=1（0x20 bit4）是 ymfm 下出声的必要条件，见文件头。
int OplOff(int ch, int op) { return (ch / 3) * 8 + (ch % 3) + op * 3; }

void WriteOplPatch(VgmWriter* v, const Options& o, int used) {
    for (int ch = 0; ch < 9; ch++) {
        for (int op = 0; op < 2; op++) {
            const int r = OplOff(ch, op);
            const bool audible = (ch < used && op == 1);
            v->Opl(static_cast<uint8_t>(0x20 + r), 0x11);   // AM/VIB=0, EG=0, KSR=1, MUL=1
            v->Opl(static_cast<uint8_t>(0x40 + r),
                   static_cast<uint8_t>(audible ? std::min(63, o.tl_base + o.tl_step * ch) : 0x3F));
            v->Opl(static_cast<uint8_t>(0x60 + r), 0xF0);   // AR=15, DR=0
            v->Opl(static_cast<uint8_t>(0x80 + r),
                   static_cast<uint8_t>(o.rr & 0x0F));      // SL=0, RR
            v->Opl(static_cast<uint8_t>(0xE0 + r), 0x00);   // 全正弦波形
        }
        v->Opl(static_cast<uint8_t>(0xC0 + ch), 0x01);      // 加法：两算子并联
    }
}

void WriteOplVowelFreqs(VgmWriter* v, const Options& o, const Vowel& vw, Record* rec) {
    for (int ch = 0; ch < kBand; ch++) {
        double hz = vw.f[ch + 1];
        if (o.snap) hz = SnapToHarmonic(hz, o.f0);
        int blk = 0, fnum = 0;
        if (!OplFnum(hz, o.opl_clock, &blk, &fnum)) {
            std::fprintf(stderr, "warn: YM3812 cannot reach %.1f Hz\n", hz);
            rec->hz[ch] = 0.0;
            continue;
        }
        v->Opl(static_cast<uint8_t>(0xA0 + ch), static_cast<uint8_t>(fnum & 0xFF));
        // 注意：这里不能带 key-on 位。CSM 的 key 是内部信号，与 0xB0 的 bit5 无关。
        v->Opl(static_cast<uint8_t>(0xB0 + ch),
               static_cast<uint8_t>((blk << 2) | ((fnum >> 8) & 3)));
        rec->reg[ch] = static_cast<uint8_t>((blk << 2) | ((fnum >> 8) & 3));
        rec->hz[ch] = (o.opl_clock / 72.0) * fnum * (1 << blk) / static_cast<double>(1 << 20);
        rec->tl[ch] = std::min(63, o.tl_base + o.tl_step * ch);
    }
}

int BuildOpl(const Options& o, VgmWriter* v, const std::vector<char>& seq,
             std::vector<Record>* out_rec, double* f0_actual) {
    WriteOplPatch(v, o, kBand);

    const Vowel* first = FindVowel(seq.empty() ? 'a' : seq[0]);
    if (!first) first = &kVowels[0];

    // Timer A：周期 = 288*(256-NA)/clock
    int na = static_cast<int>(std::lround(256.0 - (o.opl_clock / 288.0) / o.f0));
    na = std::max(0, std::min(255, na));
    const double period_s = 288.0 * (256 - na) / o.opl_clock;
    *f0_actual = 1.0 / period_s;
    const int idx_reg = 256 - na;   // OPL 的 Timer A 是 8 位（对应 4*(256-NA) 个采样）
    v->Opl(0x02, static_cast<uint8_t>(na & 0xFF));

    const uint32_t seg = static_cast<uint32_t>(std::lround(kSampleRate * o.sec_per_vowel));
    const uint32_t per = std::max(1u, static_cast<uint32_t>(std::lround(kSampleRate * period_s)));
    const uint32_t n_rec = std::max(1u, (seg + per / 2) / per);

    unsigned phoneme = 0;
    for (size_t i = 0; i < seq.size(); i++) {
        const Vowel* vw = FindVowel(seq[i]);
        if (!vw) continue;
        Record rec;
        rec.phoneme = phoneme++;
        rec.char_code = static_cast<unsigned>(static_cast<unsigned char>(vw->name));
        WriteOplVowelFreqs(v, o, *vw, &rec);
        if (i == 0) {
            v->Opl(0x08, 0x80);         // CSM = bit7
            v->Opl(0x04, 0x40 | 0x01);  // ★ bit7=0 才真启动定时器；bit6 屏蔽 Timer A 的 IRQ
        }
        rec.f0 = *f0_actual;
        rec.period = per;
        rec.idx = idx_reg;
        for (uint32_t k = 0; k < n_rec; k++) {
            Record r = rec;
            r.start = v->samples();
            out_rec->push_back(r);
            v->Wait(per);
        }
        const uint32_t written = n_rec * per;
        if (seg > written) v->Wait(seg - written);
    }

    v->Opl(0x08, 0x00);   // CSM 关
    v->Opl(0x04, 0x40);   // 停定时器
    for (int ch = 0; ch < kBand; ch++)
        v->Opl(static_cast<uint8_t>(0x40 + OplOff(ch, 1)), 0x3F);
    v->Wait(2048);
    std::printf("opl: Timer A NA=%d  period=%.1f us  F0=%.1f Hz  (%u records/vowel)\n", na,
                period_s * 1e6, *f0_actual, n_rec);
    return 0;
}

// ── CSV（与 txt2vgm / SpeechCheck 同一套列名）─────────────────────────────
std::string CsvFor(const std::vector<Record>& recs) {
    std::string s;
    s += "record,phoneme,char,block,attr,frame";
    for (int k = 0; k < kBand; k++) s += ",tl" + std::to_string(k);
    for (int k = 0; k < kBand; k++) s += ",kc" + std::to_string(k);
    s += ",timerA_index,f0_hz";
    for (int k = 0; k < kBand; k++) s += ",f" + std::to_string(k + 1) + "_hz";
    s += ",start_sample,period_samples,end_flag,noise,aux,nch\n";

    char buf[512];
    for (size_t i = 0; i < recs.size(); i++) {
        const Record& r = recs[i];
        int n = std::snprintf(buf, sizeof(buf), "%zu,%u,%02X,0000,00,0", i, r.phoneme,
                              r.char_code);
        for (int k = 0; k < kBand; k++)
            n += std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ",%d", r.tl[k]);
        for (int k = 0; k < kBand; k++)
            n += std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ",%u",
                               static_cast<unsigned>(r.reg[k]));
        n += std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ",%d,%.1f", r.idx,
                           r.f0);
        for (int k = 0; k < kBand; k++)
            n += std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ",%.1f", r.hz[k]);
        const bool last = (i + 1 == recs.size()) || (recs[i + 1].phoneme != r.phoneme);
        std::snprintf(buf + n, sizeof(buf) - static_cast<size_t>(n), ",%u,%u,%d,0,0,%d\n",
                      r.start, r.period, last ? 1 : 0, kBand);
        s += buf;
    }
    return s;
}

void Usage() {
    std::printf(
        "usage: csm2203 [--chip opn|opl] [--say a,i,u] [--f0 110]\n"
        "               [--sec 0.40] [--rr 0..15] [--tl 12] [--tl-step 4] [--no-snap]\n"
        "               [--music] [--opn-clock 3993600] [--opl-clock 3579545]\n"
        "               [--wav] [--check] [-o out.vgm]\n"
        "\n"
        "把元音（= 4 个共振峰）写成 CSM VGM + 应然值 CSV。--chip opn 用 YM2203 的\n"
        "ch3 特殊模式（4 条正弦，ch1/ch2 还能放音乐），--chip opl 用 YM3812 的全片 CSM\n"
        "（9 条正弦，但整颗芯片只能服务语音）。\n"
        "\n"
        "  --say    逗号分隔的元音字母，可用 a i u e o n\n"
        "  --f0     Timer A 的重触发率 = 声带基频，默认 110 Hz\n"
        "  --rr     E0..FF 的 RR（低 4 位）。0 = 不衰减（共振峰完整，默认），\n"
        "           越大越像脉冲串、越接近真实声门脉冲但共振峰越弱\n"
        "  --tl     F1 的 TL（OPN 7 位 / OPL 6 位），--tl-step 是每个共振峰的增量\n"
        "  --no-snap  不把共振峰吸附到 F0 的整数倍（对照用）\n"
        "  --music  只在 --chip opn 有效：在 ch1 上叠一个 440 Hz 长音，\n"
        "           验证 CSM 只影响 ch3\n"
        "  --wav     用 ymfm 渲染 .wav（OPL 只有 ymfm 能出声）\n"
        "  --check   渲染后跑 SpeechCheck 自检（隐含 --wav）\n"
        "\n"
        "★ OPL2 的 CSM 必须用 ymfm 回放：libvgm 的 fmopl 不给定时器计时，恒为静音。\n");
}

// ── 双核比对（--crosscheck）──────────────────────────────────────────────
// 做法：Goertzel 在 F0 的整数倍（1..40 次）上量能量，取每段最强的 3 个谐波序号。
//   * YM2203：ymfm 与 libvgm 两套独立实现，最强谐波必须落在同一组上（允许差 2 个）。
//     这条是"结论不是某个模拟器的怪癖"的机械证据。
//   * OPL2：ymfm 必须出声（rms > −60 dBFS）、libvgm 必须静音（rms < −170 dBFS）。
//     libvgm 一旦修好 OPL 定时器，这条就会失败 —— 那时去更新 docs/CSM-OPN-OPL.md §3.2。
namespace cross {

double Goertzel(const std::vector<int16_t>& pcm, size_t a, size_t b, int rate, double hz) {
    const double k = 2.0 * M_PI * hz / rate;
    const double co = 2.0 * std::cos(k);
    double s1 = 0, s2 = 0;
    for (size_t i = a; i < b; i++) {
        const double v = pcm[i * 2] / 32768.0;   // 交错立体声，取左声道
        const double s0 = v + co * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double p = s1 * s1 + s2 * s2 - co * s1 * s2;
    return 20.0 * std::log10(std::max(std::sqrt(std::max(p, 0.0)) / std::max<size_t>(1, b - a),
                                     1e-12));
}

double RmsDb(const std::vector<int16_t>& pcm) {
    if (pcm.empty()) return -180.0;
    double sum2 = 0;
    for (int16_t v : pcm) {
        const double x = v / 32768.0;
        sum2 += x * x;
    }
    return 20.0 * std::log10(std::max(std::sqrt(sum2 / pcm.size()), 1e-12));
}

// 每个时间窗里最强的 3 个谐波序号（1 = F0 本身）
std::vector<int> TopHarmonics(const std::vector<int16_t>& pcm, size_t a, size_t b, int rate,
                              double f0) {
    std::vector<std::pair<double, int>> all;
    for (int k = 1; k <= 40; k++) {
        const double hz = k * f0;
        if (hz >= rate / 2.0) break;
        all.emplace_back(Goertzel(pcm, a, b, rate, hz), k);
    }
    std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    std::vector<int> out;
    for (size_t i = 0; i < all.size() && out.size() < 3; i++) out.push_back(all[i].second);
    std::sort(out.begin(), out.end());
    return out;
}

std::string Join(const std::vector<int>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); i++) {
        if (i) s += ",";
        s += std::to_string(v[i]);
    }
    return s;
}

}  // namespace cross

int CrossCheck(const Options& o, const std::vector<uint8_t>& blob, const std::string& csv_path,
               const std::vector<int16_t>& pcm_ymfm) {
    std::printf("\n--- crosscheck (ymfm vs libvgm) ---\n");

    std::string perr;
    const std::vector<int16_t> pcm_libvgm = speech::RenderVgm(blob, kSampleRate, &perr);
    if (pcm_libvgm.empty() && !perr.empty()) {
        std::fprintf(stderr, "FAIL: libvgm render failed: %s\n", perr.c_str());
        return 1;
    }

    const double d_ymfm = cross::RmsDb(pcm_ymfm);
    const double d_lib = cross::RmsDb(pcm_libvgm);
    std::printf("  ymfm rms = %6.1f dBFS   libvgm rms = %7.1f dBFS\n", d_ymfm, d_lib);

    if (o.chip == "opl") {
        // OPL：ymfm 必须有声、libvgm 必须静音
        int bad = 0;
        if (d_ymfm < -60.0) {
            std::fprintf(stderr, "  FAIL: ymfm 渲染 YM3812 也没声（%.1f dBFS）\n", d_ymfm);
            bad = 1;
        } else {
            std::printf("  OK: ymfm 出声（YM3812 CSM 需要 AR=15 且 KSR=1）\n");
        }
        if (d_lib > -170.0) {
            std::fprintf(stderr,
                         "  FAIL: libvgm 让 OPL2 出声了（%.1f dBFS）—— 说明它的 OPL 定时器\n"
                         "        已被修好；请更新 docs/CSM-OPN-OPL.md 并把这条断言反过来\n",
                         d_lib);
            bad = 1;
        } else {
            std::printf("  OK: libvgm 静音（fmopl 里 T[0] 只被赋值、从不递减）\n");
        }
        return bad;
    }

    // YM2203：逐段比对最强谐波
    const std::vector<speech::CsvRow> rows = speech::ReadCsv(csv_path);
    const double f0 = rows.empty() ? o.f0 : rows[rows.size() / 2].f0;
    const size_t frames = std::min(pcm_ymfm.size(), pcm_libvgm.size()) / 2;
    const int segs = 5;
    const size_t seg = frames / segs;
    int bad = 0;
    for (int s = 0; s < segs && seg > 8; s++) {
        const size_t a = static_cast<size_t>(s) * seg + seg / 4;
        const size_t b = a + seg / 2;
        const auto a1 = cross::TopHarmonics(pcm_ymfm, a, b, kSampleRate, f0);
        const auto a2 = cross::TopHarmonics(pcm_libvgm, a, b, kSampleRate, f0);
        bool same = a1.size() == a2.size();
        for (size_t i = 0; same && i < a1.size(); i++) same = std::abs(a1[i] - a2[i]) <= 2;
        std::printf("  seg%d  ymfm=[%s]  libvgm=[%s]  %s\n", s, cross::Join(a1).c_str(),
                    cross::Join(a2).c_str(), same ? "OK" : "MISMATCH");
        if (!same) bad = 1;
    }
    if (bad) {
        std::fprintf(stderr, "  FAIL: 两个核给出的最强谐波不同\n");
    } else {
        std::printf("  OK: 两套独立实现逐段一致\n");
    }
    return bad;
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& blob) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", path.c_str());
        return false;
    }
    const bool ok = std::fwrite(blob.data(), 1, blob.size(), f) == blob.size();
    std::fclose(f);
    return ok;
}

std::string StemOf(const std::string& p) {
    const size_t sep = p.find_last_of("/\\");
    const size_t dot = p.find_last_of('.');
    if (dot == std::string::npos || (sep != std::string::npos && dot < sep)) return p;
    return p.substr(0, dot);
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        auto next = [&](const char* def) -> std::string {
            if (i + 1 >= argc) return def;
            return argv[++i];
        };
        if (!std::strcmp(a, "-h") || !std::strcmp(a, "--help")) {
            Usage();
            return 0;
        } else if (!std::strcmp(a, "--chip")) {
            o.chip = next("opn");
        } else if (!std::strcmp(a, "--say")) {
            o.say = next("a,i,u,e,o");
        } else if (!std::strcmp(a, "--f0")) {
            o.f0 = std::atof(next("110").c_str());
        } else if (!std::strcmp(a, "--sec")) {
            o.sec_per_vowel = std::atof(next("0.40").c_str());
        } else if (!std::strcmp(a, "--rr")) {
            o.rr = static_cast<int>(std::strtol(next("0").c_str(), nullptr, 0));
        } else if (!std::strcmp(a, "--tl")) {
            o.tl_base = static_cast<int>(std::strtol(next("-1").c_str(), nullptr, 0));
        } else if (!std::strcmp(a, "--tl-step")) {
            o.tl_step = static_cast<int>(std::strtol(next("4").c_str(), nullptr, 0));
        } else if (!std::strcmp(a, "--no-snap")) {
            o.snap = false;
        } else if (!std::strcmp(a, "--music")) {
            o.music = true;
        } else if (!std::strcmp(a, "--opn-clock")) {
            o.opn_clock = static_cast<uint32_t>(std::strtoul(next("3993600").c_str(), nullptr, 0));
        } else if (!std::strcmp(a, "--opl-clock")) {
            o.opl_clock = static_cast<uint32_t>(std::strtoul(next("3579545").c_str(), nullptr, 0));
        } else if (!std::strcmp(a, "--wav") || !std::strcmp(a, "--write-wav")) {
            o.wav = true;
        } else if (!std::strcmp(a, "--render")) {
            const std::string v = next("ymfm");
            if (v == "libvgm") {
                o.render_libvgm = true;
            } else if (v != "ymfm") {
                std::fprintf(stderr, "error: --render wants ymfm|libvgm, got '%s'\n",
                             v.c_str());
                return 1;
            }
        } else if (!std::strcmp(a, "--crosscheck")) {
            o.wav = true;
            o.crosscheck = true;
        } else if (!std::strcmp(a, "--check")) {
            o.wav = true;
            o.check = true;
        } else if (!std::strcmp(a, "-o")) {
            o.out = next("out/csm-opn/csm.vgm");
        } else if (a[0] == '-') {
            std::fprintf(stderr, "unknown option: %s\n", a);
            return 1;
        } else {
            o.out = a;
        }
    }
    if (o.f0 < 40.0 || o.f0 > 1000.0) {
        std::fprintf(stderr, "error: --f0 40..1000\n");
        return 1;
    }
    if (o.chip != "opn" && o.chip != "opl") {
        std::fprintf(stderr, "error: --chip must be opn or opl\n");
        return 1;
    }
    // TL 的芯片默认值（见 Options 里的实测注释）：-1 = 没显式给 --tl
    if (o.tl_base < 0) o.tl_base = (o.chip == "opn") ? 6 : 2;

    std::vector<char> seq;
    for (char c : o.say) {
        if (c == ',' || c == ' ') continue;
        if (!FindVowel(c)) {
            std::fprintf(stderr, "error: unknown vowel '%c' (use a i u e o n)\n", c);
            return 1;
        }
        seq.push_back(c);
    }
    if (seq.empty()) {
        std::fprintf(stderr, "error: empty --say\n");
        return 1;
    }

    VgmWriter vgm;
    std::vector<Record> recs;
    double f0_actual = o.f0;
    const int rc = (o.chip == "opn") ? BuildOpn(o, &vgm, seq, &recs, &f0_actual)
                                     : BuildOpl(o, &vgm, seq, &recs, &f0_actual);
    if (rc != 0) return rc;

    const uint32_t opn = (o.chip == "opn") ? o.opn_clock : 0;
    const uint32_t opl = (o.chip == "opl") ? o.opl_clock : 0;
    const std::vector<uint8_t> blob = vgm.Finish(opn, opl);
    if (!WriteFile(o.out, blob)) return 3;

    const std::string csv_path = StemOf(o.out) + ".csv";
    const std::string csv = CsvFor(recs);
    {
        FILE* f = std::fopen(csv_path.c_str(), "wb");
        if (!f) {
            std::fprintf(stderr, "error: cannot write %s\n", csv_path.c_str());
            return 3;
        }
        std::fwrite(csv.data(), 1, csv.size(), f);
        std::fclose(f);
    }

    std::printf("say = %s   snap = %s   chip = %s\n", o.say.c_str(), o.snap ? "on" : "off",
                o.chip.c_str());
    std::printf("vgm = %s  (%zu bytes, %u samples, %.2f s)\n", o.out.c_str(), blob.size(),
                vgm.samples(), vgm.samples() / static_cast<double>(kSampleRate));
    std::printf("csv = %s  (%zu records)\n", csv_path.c_str(), recs.size());

    if (o.wav || o.check || o.crosscheck) {
        std::string perr;
        const std::vector<int16_t> pcm = o.render_libvgm
                                             ? speech::RenderVgm(blob, kSampleRate, &perr)
                                             : speech::RenderVgmYmfm(blob, kSampleRate, &perr);
        if (pcm.empty()) {
            std::fprintf(stderr, "error: render failed: %s\n", perr.c_str());
            if (o.check || o.crosscheck) return 1;
        } else {
            const std::string wav_path = StemOf(o.out) + ".wav";
            if (!speech::WriteWav16Stereo(wav_path, pcm, kSampleRate)) {
                std::fprintf(stderr, "error: cannot write %s\n", wav_path.c_str());
                if (o.check || o.crosscheck) return 1;
            } else {
                std::printf("wav = %s  (%zu frames, %.2f s)\n", wav_path.c_str(),
                            pcm.size() / 2, pcm.size() / 2.0 / kSampleRate);
            }
            if (o.crosscheck && !o.render_libvgm) {
                if (CrossCheck(o, blob, csv_path, pcm) != 0) return 1;
            }
            if (o.check) {
                speech::Wav w;
                std::string rerr;
                if (!speech::ReadWav(wav_path, &w, &rerr)) {
                    std::fprintf(stderr, "error: %s\n", rerr.c_str());
                    return 1;
                }
                const std::vector<speech::CsvRow> rows = speech::ReadCsv(csv_path);
                const speech::CheckResult cr = speech::RunChecks(w, rows);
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