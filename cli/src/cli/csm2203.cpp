// csm2203 —— 把 CSM 共振峰合成套到 OPN 系（YM2203）与 OPL2（YM3812）上。
//
// 与 csm2vgm（CX5M/YM2151 的 ROM 音素重现）不同，本工具不读任何 ROM：
// 它直接把"元音 = 4 个共振峰"这个模型写成寄存器写序列，用来验证两条新芯片路径。
// 结论与实测数据见 docs/CSM-OPN-OPL.md。
//
// 两条路径的硬约束（全部来自 refs/libvgm 与 refs/furnace/…/ymfm 源码 + 本工具实跑）：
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
//       （fmopn.c:2387-2390 的 refresh_fc_eg_slot 顺序 = fc[1],fc[2],fc[0],ch.fc 映射到
//        SLOT1,SLOT2,SLOT3,SLOT4，而 SLOT1..4 = 索引 0,2,1,3）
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
//     * 但代价换来 9 条独立正弦（每通道用载波、调制器 TL 拉满即可），
//       比 OPN 的 4 条、OPM 的 8 条都多。
//     * ★ 在 ymfm（逐周期模型）上必须 AR=15 **且 KSR=1** 才出声：
//       OPL 的瞬时起音判据是 effective_rate(AR) >= 62，KSR=0 时 AR=15 只到 60，
//       而 CSM 的 key-off 在 key-on 后 1 个采样就来了 ⇒ 包络停在起音途中 ⇒ 无声。
//       libvgm 的 fmopl 没有这个坎（它把 AR=15 当瞬时），但 libvgm 根本不给 OPL
//       定时器计时，所以两条路都没法在 libvgm 里回放 OPL2 的 CSM。
//     * Timer A 周期 = 288*(256-NA)/clock 秒（= 4*(256-NA) 个采样 @ clock/72）。
//     * OPL 的 CSM 也是 key-on→key-off 同刻，所以 AR=15 + RR=0（+ D1L 保持）才留得住音。
//     * 算子寄存器偏移不是线性：ch0..2 → 0x00..0x02，ch3..5 → 0x08..0x0A，
//       ch6..8 → 0x10..0x12；载波 = 调制器偏移 + 3。
//
// 用法：
//   csm2203 --chip opn --say a,i,u,e,o -o out/csm-opn/opn_vowels.vgm
//   csm2203 --chip opl --say a,i,u --f0 100 -o out/csm-opn/opl_vowels.vgm
//   csm2203 --chip opn --say a --music 1 -o out/csm-opn/opn_vowel_with_music.vgm

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kSampleRate = 44100;
constexpr uint32_t kOpnClock = 3993600;    // YM2203 常见值（PC-88/98 与多数声卡）
constexpr uint32_t kOplClock = 3579545;    // OPL2 标准值

// ── VGM 写出 ─────────────────────────────────────────────────────────────
class VgmWriter {
public:
    void Opn(uint8_t r, uint8_t v) { data_.push_back(0x55); data_.push_back(r); data_.push_back(v); }
    void Opl(uint8_t r, uint8_t v) { data_.push_back(0x5A); data_.push_back(r); data_.push_back(v); }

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
        PutLE32(&out, 0x44, ym2203_clock);   // YM2203
        PutLE32(&out, 0x50, ym3812_clock);   // YM3812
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
struct Vowel { char name; double f[5]; };   // f[0] 留空，用 f[1..4]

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
// 共振峰不在谐波上时能量会漏到相邻谐波（实测 ±1 次谐波抬 10~15 dB），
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
            if (OpnPhaseHz(blk, mid, clock, mul) <= hz) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        if (best >= 0) { *blk_out = blk; *fnum_out = best; return true; }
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
constexpr int kOpnFormantSlot[4] = {1, 0, 2, 3};   // 见文件头注释

// ch3 特殊模式的频率寄存器：先高字节、后低字节（共用暂存）
constexpr uint8_t kOpnFnHi[4] = {0xAC, 0xAD, 0xAE, 0xA6};
constexpr uint8_t kOpnFnLo[4] = {0xA8, 0xA9, 0xAA, 0xA2};

struct Options {
    std::string chip = "opn";
    std::string say = "a,i,u,e,o";
    double f0 = 110.0;
    double sec_per_vowel = 0.40;
    int rr = 0;              // 0 = 不衰减（共振峰撑满整个 F0 周期）
    int tl_base = 0x06;      // F1 的 TL，往后每个共振峰 +4
    bool snap = true;
    bool music = false;      // YM2203：在 ch1 上叠一条 440 Hz 长音
    uint32_t opn_clock = kOpnClock;
    uint32_t opl_clock = kOplClock;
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
    for (int fm = 0; fm < 4; fm++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + kOpnFormantSlot[fm] * 4 + 2);
        v->Opn(base + 0x00, 0x01);                              // DT=0, MUL=1
        v->Opn(base + 0x10, static_cast<uint8_t>(o.tl_base + 4 * fm) & 0x7F);  // TL
        v->Opn(base + 0x20, 0x1F);                              // KS=0, AR=31
        v->Opn(base + 0x30, 0x00);                              // AM off, DR=0
        v->Opn(base + 0x40, 0x00);                              // SR=0
        v->Opn(base + 0x50, static_cast<uint8_t>(o.rr & 0x0F)); // SL=0, RR
        v->Opn(base + 0x60, 0x00);                              // SSG-EG off
    }

    v->Opn(0xB2, 0x07);   // ch3：ALG=7，4 算子并联相加
}

void WriteOpnVowelFreqs(VgmWriter* v, const Options& o, const Vowel& vw) {
    for (int fm = 0; fm < 4; fm++) {
        double hz = vw.f[fm + 1];
        if (o.snap) hz = SnapToHarmonic(hz, o.f0);
        int blk = 0, fnum = 0;
        if (!OpnFnum(hz, o.opn_clock, 1, &blk, &fnum)) {
            std::fprintf(stderr, "warn: YM2203 cannot reach %.1f Hz\n", hz);
            continue;
        }
        // 高字节必须紧接低字节：libvgm/ymfm 都用一个共享暂存存 block
        v->Opn(kOpnFnHi[fm], static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7)));
        v->Opn(kOpnFnLo[fm], static_cast<uint8_t>(fnum & 0xFF));
    }
}

void SetupOpnMusic(VgmWriter* v, const Options& o) {
    // ch1 上放一个 440 Hz 长音（载波出声、调制器静音、ALG=7 并联）
    const uint8_t ch = 1;
    for (int slot = 0; slot < 4; slot++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + slot * 4 + ch);
        v->Opn(base + 0x10, slot == 1 ? 0x00 : 0x7F);   // 只留 slot 索引 1 出声
    }
    v->Opn(0xB1, 0x07);
    int blk = 0, fnum = 0;
    OpnFnum(440.0, o.opn_clock, 1, &blk, &fnum);
    v->Opn(0xA5, static_cast<uint8_t>((blk << 3) | ((fnum >> 8) & 7)));
    v->Opn(0xA1, static_cast<uint8_t>(fnum & 0xFF));
    v->Opn(0x28, 0xF1);   // key on ch1（高 4 位算子掩码 + 低 2 位通道号）
}

int BuildOpn(const Options& o, VgmWriter* v, const std::vector<char>& seq) {
    WriteOpnPatch(v, o);
    if (o.music) SetupOpnMusic(v, o);

    // Timer A：周期 = 72*(1024-TA)/clock
    int ta = static_cast<int>(std::lround(1024.0 - (o.opn_clock / 72.0) / o.f0));
    ta = std::max(0, std::min(1023, ta));
    v->Opn(0x24, static_cast<uint8_t>((ta >> 2) & 0xFF));
    v->Opn(0x25, static_cast<uint8_t>(ta & 0x03));

    // 第一个元音的共振峰先写好，再开 CSM（CSM 一开就是立刻触发）
    const Vowel* first = FindVowel(seq.empty() ? 'a' : seq[0]);
    if (!first) first = &kVowels[0];
    WriteOpnVowelFreqs(v, o, *first);
    v->Opn(0x27, 0x81);   // ★ CSM(bit7) + load Timer A(bit0)

    const uint32_t seg = static_cast<uint32_t>(std::lround(kSampleRate * o.sec_per_vowel));
    v->Wait(seg);

    for (size_t i = 1; i < seq.size(); i++) {
        const Vowel* vw = FindVowel(seq[i]);
        if (!vw) {
            std::fprintf(stderr, "warn: unknown vowel '%c', skipped\n", seq[i]);
            continue;
        }
        WriteOpnVowelFreqs(v, o, *vw);
        v->Wait(seg);
    }

    // 收尾：关 CSM，把 ch3 的 TL 拉满静音
    v->Opn(0x27, 0x40);
    for (int fm = 0; fm < 4; fm++) {
        const uint8_t base = static_cast<uint8_t>(0x30 + kOpnFormantSlot[fm] * 4 + 2);
        v->Opn(base + 0x10, 0x7F);
    }
    v->Wait(2048);
    std::printf("opn: Timer A TA=%d  period=%.1f us  F0=%.1f Hz\n", ta,
                72.0 * (1024 - ta) / o.opn_clock * 1e6,
                1e6 / (72.0 * (1024 - ta) / o.opn_clock * 1e6));
    return 0;
}

// ── YM3812 路径 ──────────────────────────────────────────────────────────
// 9 通道各用载波当一条正弦；调制器 TL 拉满。通道 0..3 承载 4 个共振峰。
// ★ KSR=1（0x20 bit4）是 ymfm 下出声的必要条件，见文件头。
void WriteOplPatch(VgmWriter* v, const Options& o, int used) {
    // OPL 寄存器偏移：0x00..0x02 / 0x08..0x0A / 0x10..0x12
    auto off = [](int ch, int op) { return (ch / 3) * 8 + (ch % 3) + op * 3; };
    for (int ch = 0; ch < 9; ch++) {
        for (int op = 0; op < 2; op++) {
            const int r = off(ch, op);
            const bool audible = (ch < used && op == 1);
            v->Opl(static_cast<uint8_t>(0x20 + r), 0x11);   // AM/VIB=0, EG=0, KSR=1, MUL=1
            v->Opl(static_cast<uint8_t>(0x40 + r),
                   static_cast<uint8_t>(audible ? (o.tl_base + 4 * ch) & 0x3F : 0x3F));
            v->Opl(static_cast<uint8_t>(0x60 + r), 0xF0);   // AR=15, DR=0
            v->Opl(static_cast<uint8_t>(0x80 + r),
                   static_cast<uint8_t>(o.rr & 0x0F));      // SL=0, RR
            v->Opl(static_cast<uint8_t>(0xE0 + r), 0x00);   // 全正弦波形
        }
        v->Opl(static_cast<uint8_t>(0xC0 + ch), 0x01);      // 加法：两算子并联
    }
}

void WriteOplVowelFreqs(VgmWriter* v, const Options& o, const Vowel& vw) {
    for (int ch = 0; ch < 4; ch++) {
        double hz = vw.f[ch + 1];
        if (o.snap) hz = SnapToHarmonic(hz, o.f0);
        int blk = 0, fnum = 0;
        if (!OplFnum(hz, o.opl_clock, &blk, &fnum)) {
            std::fprintf(stderr, "warn: YM3812 cannot reach %.1f Hz\n", hz);
            continue;
        }
        v->Opl(static_cast<uint8_t>(0xA0 + ch), static_cast<uint8_t>(fnum & 0xFF));
        // 注意：这里不能带 key-on 位。CSM 的 key 是内部信号，与 0xB0 的 bit5 无关。
        v->Opl(static_cast<uint8_t>(0xB0 + ch),
               static_cast<uint8_t>((blk << 2) | ((fnum >> 8) & 3)));
    }
}

int BuildOpl(const Options& o, VgmWriter* v, const std::vector<char>& seq) {
    WriteOplPatch(v, o, 4);

    const Vowel* first = FindVowel(seq.empty() ? 'a' : seq[0]);
    if (!first) first = &kVowels[0];
    WriteOplVowelFreqs(v, o, *first);

    // Timer A：周期 = 288*(256-NA)/clock
    int na = static_cast<int>(std::lround(256.0 - (o.opl_clock / 288.0) / o.f0));
    na = std::max(0, std::min(255, na));
    v->Opl(0x02, static_cast<uint8_t>(na & 0xFF));
    v->Opl(0x08, 0x80);         // CSM = bit7
    v->Opl(0x04, 0x40 | 0x01);  // ★ bit7=0 才真启动定时器；bit6 屏蔽 Timer A 的 IRQ

    const uint32_t seg = static_cast<uint32_t>(std::lround(kSampleRate * o.sec_per_vowel));
    v->Wait(seg);
    for (size_t i = 1; i < seq.size(); i++) {
        const Vowel* vw = FindVowel(seq[i]);
        if (!vw) continue;
        WriteOplVowelFreqs(v, o, *vw);
        v->Wait(seg);
    }

    v->Opl(0x08, 0x00);   // CSM 关
    v->Opl(0x04, 0x40);   // 停定时器
    for (int ch = 0; ch < 4; ch++)
        v->Opl(static_cast<uint8_t>(0x40 + ((ch / 3) * 8 + (ch % 3) + 3)), 0x3F);
    v->Wait(2048);
    std::printf("opl: Timer A NA=%d  period=%.1f us  F0=%.1f Hz\n", na,
                288.0 * (256 - na) / o.opl_clock * 1e6,
                1e6 / (288.0 * (256 - na) / o.opl_clock * 1e6));
    return 0;
}

void Usage() {
    std::printf(
        "usage: csm2203 [--chip opn|opl] [--say a,i,u] [--f0 110]\n"
        "               [--sec 0.40] [--rr 0..15] [--tl 6] [--no-snap]\n"
        "               [--music] [--opn-clock 3993600] [--opl-clock 3579545]\n"
        "               [-o out.vgm]\n"
        "\n"
        "把元音（= 4 个共振峰）写成 CSM VGM。--chip opn 用 YM2203 的 ch3 特殊模式\n"
        "（4 条正弦，ch1/ch2 还能放音乐），--chip opl 用 YM3812 的全片 CSM\n"
        "（9 条正弦，但整颗芯片只能服务语音）。\n"
        "\n"
        "  --say    逗号分隔的元音字母，可用 a i u e o n\n"
        "  --f0     Timer A 的重触发率 = 声带基频，默认 110 Hz\n"
        "  --rr     E0..FF 的 RR（低 4 位）。0 = 不衰减（共振峰完整，默认），\n"
        "           越大越像脉冲串、越接近真实声门脉冲但共振峰越弱\n"
        "  --no-snap  不把共振峰吸附到 F0 的整数倍（对照用）\n"
        "  --music  只在 --chip opn 有效：在 ch1 上叠一个 440 Hz 长音，\n"
        "           验证 CSM 只影响 ch3\n");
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

}  // namespace

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        auto next = [&](const char* def) -> std::string {
            if (i + 1 >= argc) return def;
            return argv[++i];
        };
        if (!std::strcmp(a, "-h") || !std::strcmp(a, "--help")) { Usage(); return 0; }
        else if (!std::strcmp(a, "--chip")) o.chip = next("opn");
        else if (!std::strcmp(a, "--say")) o.say = next("a,i,u,e,o");
        else if (!std::strcmp(a, "--f0")) o.f0 = std::atof(next("110").c_str());
        else if (!std::strcmp(a, "--sec")) o.sec_per_vowel = std::atof(next("0.40").c_str());
        else if (!std::strcmp(a, "--rr")) o.rr = static_cast<int>(std::strtol(next("0").c_str(), nullptr, 0));
        else if (!std::strcmp(a, "--tl")) o.tl_base = static_cast<int>(std::strtol(next("6").c_str(), nullptr, 0));
        else if (!std::strcmp(a, "--no-snap")) o.snap = false;
        else if (!std::strcmp(a, "--music")) o.music = true;
        else if (!std::strcmp(a, "--opn-clock")) o.opn_clock = static_cast<uint32_t>(std::strtoul(next("3993600").c_str(), nullptr, 0));
        else if (!std::strcmp(a, "--opl-clock")) o.opl_clock = static_cast<uint32_t>(std::strtoul(next("3579545").c_str(), nullptr, 0));
        else if (!std::strcmp(a, "-o")) o.out = next("out/csm-opn/csm.vgm");
        else if (a[0] == '-') { std::fprintf(stderr, "unknown option: %s\n", a); return 1; }
        else o.out = a;
    }
    if (o.f0 < 40.0 || o.f0 > 1000.0) {
        std::fprintf(stderr, "error: --f0 40..1000\n");
        return 1;
    }
    if (o.chip != "opn" && o.chip != "opl") {
        std::fprintf(stderr, "error: --chip must be opn or opl\n");
        return 1;
    }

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
    const int rc = (o.chip == "opn") ? BuildOpn(o, &vgm, seq) : BuildOpl(o, &vgm, seq);
    if (rc != 0) return rc;

    const uint32_t opn = (o.chip == "opn") ? o.opn_clock : 0;
    const uint32_t opl = (o.chip == "opl") ? o.opl_clock : 0;
    const std::vector<uint8_t> blob = vgm.Finish(opn, opl);
    if (!WriteFile(o.out, blob)) return 3;

    std::printf("say = %s   snap = %s\n", o.say.c_str(), o.snap ? "on" : "off");
    std::printf("vgm = %s  (%zu bytes, %u samples, %.2f s)\n", o.out.c_str(), blob.size(),
                vgm.samples(), vgm.samples() / static_cast<double>(kSampleRate));
    return 0;
}