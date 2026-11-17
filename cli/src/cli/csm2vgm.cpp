// csm2vgm —— 用 YRM-104 / SFG-05 的 CSM 语义生成 YM2151 语音 VGM。
//
// 所有音素数据都从 ROM 偏移读出来（docs/CX5M-CSM-DECOMPILED.md 已逐字节钉死），
// 本程序不手抄任何表：
//
//   0x825C / 0x82C2 / 0x8300 / 0x830C / 0x8358 / 0x836C / 0x8376
//       7 张 char→block 表                                     §4.8(a)
//   block = 一串 8 字节帧，下一个更大的 block 地址就是结束边界    §4.8(b)
//   0x896F  T1：帧字节(7 bit) → 7 位中间量                        §4.10(b)
//   0x89EF  T2：中间量 → 合法 KC 字节                            §4.10(a)
//   0x812A  SAY 头字节 0（P 1..24）→ Timer A 起点档               §4.8
//   0x814F  SAY 头字节 1（S 1..8） → Timer B 档（不发声，只记录） §4.11(j)
//
// 信号模型（§4.10(e) / §4.11(c,f) / §4.13）：
//   * CSM 用 4 个通道，一个通道一条正弦 → 4 个共振峰。
//     每条记录 SFG05 写 4 个 TL（0x60..0x63，OP0 of ch0..3）和 4 个 KC（0x28..0x2B），
//     所以 KC = 共振峰频率、TL = 共振峰幅度。
//   * Timer A 周期 = 声门脉冲率 = F0；CSM 每次溢出把 4 个通道相位清零。
//   * 一个音素的记录数 = 16·v（v = 字符码低 4 位；v=1 是 帧数+10，v=0 是 帧数+2）。
//   * 语调 = (0xE181) 高字节 + (0xE1A4) 低字节拼成的 16 位累加器：
//       index = acc >> 6，period = 64·(1024−index) 主时钟；
//     音素起点做一次粗调 ±0x400，之后按属性字节 bits4-6 选的方向逐组漂移。
//
// 我们自己补的部分（CSV 里标 patch=ours，其余都是 ROM 值）：
//   CON=7 / DT1=0 / MUL=1 / D1R=0 / D2R=0，让每个通道就是一条纯正弦。
//   ROM 自己保证的照抄：AR=0x1F（CSM 必需）、全 32 算子 TL=0x7F 起（0x1EAA）、
//   D1L/RR=0x0F（0x1195 对 0xE0..0xFF 写 0x0F）、KO 全关（0x1EAA）。
//
// 用法：
//   csm2vgm [--rom path] [--seq B1,B2,B3,B4,B5] [--p 6] [--s 5] [--v 8]
//           [-o out/cx5m/csm_say_aiueo.vgm]
//
// 同时写同名 .csv：每条 CSM 记录的应然寄存器值，供 wavcheck 对照。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

const uint16_t kRomBase = 0x4000;
const uint32_t kChipClock = 3579545;
const uint32_t kSampleRate = 44100;

struct Rom {
    std::vector<uint8_t> data;

    bool Load(const std::string& path) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) {
            std::fprintf(stderr, "error: cannot open %s\n", path.c_str());
            return false;
        }
        std::fseek(f, 0, SEEK_END);
        long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        data.resize(static_cast<size_t>(n));
        size_t got = std::fread(data.data(), 1, data.size(), f);
        std::fclose(f);
        if (got != data.size()) {
            std::fprintf(stderr, "error: short read on %s\n", path.c_str());
            return false;
        }
        return true;
    }

    bool Has(uint32_t va, size_t n = 1) const {
        if (va < kRomBase) return false;
        size_t o = va - kRomBase;
        return o + n <= data.size();
    }
    uint8_t b(uint32_t va) const { return data[va - kRomBase]; }
    uint16_t w(uint32_t va) const {
        size_t o = va - kRomBase;
        return static_cast<uint16_t>(data[o] | (data[o + 1] << 8));
    }
};

struct CharTable {
    uint16_t addr;
    uint8_t base;
    uint8_t count;
};

const CharTable kTables[] = {
    {0x825C, 0xB0, 48}, {0x82C2, 0xE0, 31}, {0x8300, 0xAA, 6},
    {0x830C, 0x36, 38}, {0x8358, 0x66, 10}, {0x836C, 0x7A, 5},
    {0x8376, 0x2A, 5},
};

const uint16_t kT1Addr = 0x896F;
const uint16_t kT2Addr = 0x89EF;
const uint16_t kSeedTab = 0x812A;    // 24 项，P=1..24
const uint16_t kTimerBTab = 0x814F;  // 8 项，S=1..8

// ── VGM 写出 ─────────────────────────────────────────────────────────────
class VgmWriter {
public:
    void Reg(uint8_t r, uint8_t v) {
        data_.push_back(0x54);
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
        data_.push_back(0x66);  // end of stream
        std::vector<uint8_t> out(0x80, 0);
        std::memcpy(out.data(), "Vgm ", 4);
        PutLE32(&out, 0x04, static_cast<uint32_t>(0x80 - 4 + data_.size()));  // EOF offset
        PutLE32(&out, 0x08, 0x150);       // version
        PutLE32(&out, 0x0C, 0);           // SN76489 clock
        PutLE32(&out, 0x10, 0);           // YM2413 clock
        PutLE32(&out, 0x14, 0);           // GD3 offset
        PutLE32(&out, 0x18, samples_);    // total samples
        PutLE32(&out, 0x1C, 0);           // loop offset: no loop
        PutLE32(&out, 0x20, 0);           // loop samples: none
        PutLE32(&out, 0x24, 60);          // rate
        PutLE32(&out, 0x30, kChipClock);  // ★ YM2151 clock
        PutLE32(&out, 0x34, 0x80 - 0x34); // ★ data offset, relative to 0x34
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

// ── 帧解码（§4.8(b) / §4.10）─────────────────────────────────────────────
struct DecodedFrame {
    uint8_t tl[4];
    uint8_t kc[4];
};

// 0x858B：A += bias；溢出夹 0x7F；再减浊音档，下溢夹 0
uint8_t ApplyTl208(uint32_t v, uint8_t bias, uint8_t voicing) {
    v += bias;
    if (v & 0x80) v = 0x7F;
    int t = static_cast<int>(v) - static_cast<int>(voicing);
    if (t < 0) t = 0;
    return static_cast<uint8_t>(t & 0x7F);
}

DecodedFrame DecodeFrame(const Rom& rom, const uint8_t* f, uint8_t bias, uint8_t voicing) {
    DecodedFrame d{};
    uint32_t s[4];

    s[0] = static_cast<uint32_t>(f[0] & 0x7F) + 2;
    if (s[0] & 0x80) s[0] = 0x7F;
    s[0] &= 0x7F;

    s[1] = static_cast<uint32_t>(f[1]) + 2;
    if (s[1] & 0x80) s[1] = 0x7F;
    s[1] &= 0x7F;

    if (f[2] == 0x7F) {
        s[2] = 0x7F;
    } else {
        int t = static_cast<int>(f[2]) - 4;
        s[2] = t < 0 ? 0 : static_cast<uint32_t>(t);
    }
    if (f[3] == 0x7F) {
        s[3] = 0x7F;
    } else {
        int t = static_cast<int>(f[3]) - 8;
        s[3] = t < 0 ? 0 : static_cast<uint32_t>(t);
    }

    for (int i = 0; i < 4; i++) d.tl[i] = ApplyTl208(s[i], bias, voicing);

    const uint8_t src[4] = {static_cast<uint8_t>(f[4] & 0x7F), f[5], f[6], f[7]};
    for (int i = 0; i < 4; i++) {
        uint8_t mid = rom.b(kT1Addr + src[i]);
        d.kc[i] = rom.b(kT2Addr + mid);
    }
    return d;
}

// ── KC → Hz ──────────────────────────────────────────────────────────────
// ★ 音名阶梯从 C# 起步，不是从 C 起步。这是实测出来的：
//   CSM 关、单通道纯正弦、过零计数（out/tmpbuild/kcs_*.wav → measure_kc）：
//     KC 0x40 → 276 Hz, 0x42 → 312, 0x44 → 330, 0x46 → 369, 0x48 → 393,
//        0x4A → 441 (= A4), 0x4C → 465, 0x4E → 522 (= C5)
//   0x4A = 440 说明低四位 0x0A 就是 A ⇒ 0x00 = C#、0x0E = 下一八度的 C。
//   按 C 起步的老公式把每个音都算低一个半音（0x40 会成 261.6 Hz，实际 276）。
//   libvgm 的 phaseinc_rom 与 ymfm 的 Viens 表在这一点上与实测一致。
double KcToHz(uint8_t kc) {
    static const int kCode[12] = {0x00, 0x01, 0x02, 0x04, 0x05, 0x06,
                                  0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E};
    const int oct = (kc >> 4) & 7;
    const int code = kc & 0x0F;
    for (int i = 0; i < 12; i++) {
        if (kCode[i] != code) continue;
        // 0x0E 是"下一八度的 C"，所以半音数 +1；绝对半音以 C4(=48) 为基准。
        const int abs_semi = oct * 12 + i + 1;
        return 261.6255653 * std::pow(2.0, (abs_semi - 48) / 12.0);
    }
    return 0.0;
}

// ── 记录数（§4.11(g)）────────────────────────────────────────────────────
uint32_t RecordCount(uint8_t attr, size_t frames) {
    uint8_t v = attr & 0x0F;
    if (v >= 2) return 16u * v;
    if (v == 1) return static_cast<uint32_t>(frames) + 10;
    return static_cast<uint32_t>(frames) + 2;
}

// ── 语调累加器（§4.11(f) / §4.11(l)）────────────────────────────────────
//
// 逐字节照 0x8A6F..0x8B52。要点：累加器是 (0xE181) 高字节 + (0xE1A4) 低字节
// 拼成的 16 位字，index = word >> 6（低 6 位是小数部分）；每条记录占 2 字节，
// 低字节的 bit7 是"本音素最后一条"的结束标志（0x8B45 的 ADD A,0x80）。
struct Intonation {
    uint16_t word = 0;

    // 一个音素的全部记录，返回 index 序列 + 每条的 end 标志。
    void Phoneme(uint8_t attr, uint8_t seed, uint32_t n_rec, bool first, bool last,
                 const char** mode, std::vector<uint16_t>* idx, std::vector<uint8_t>* endf) {
        const uint16_t S = static_cast<uint16_t>(seed << 8);
        const bool steady = (attr & 0x70) == 0;
        const bool bit4 = (attr & 0x10) != 0;
        const bool bit6 = !bit4 && (attr & 0x40) != 0;

        // 0x8A98 / 0x8ABB：只在 n == 1 且**非稳态**时把 (0xE181) 重置成 seed。
        // 稳态分支不重置 —— 它的初值是 0x8081 写进去的 0，然后靠折半往上收敛。
        if (first && !steady) word = S;

        idx->clear();
        endf->clear();
        idx->reserve(n_rec);
        endf->reserve(n_rec);

        // 0x8ACE：稳态分支只有 n==1 才折半收敛，n>1 落到 0x8ADC 的漂移
        if (steady && first) {
            *mode = "steady";
            for (uint32_t i = 0; i < n_rec; i++) {
                word = static_cast<uint16_t>((word + S) >> 1);
                idx->push_back(static_cast<uint16_t>((word >> 6) & 0x3FF));
                endf->push_back(0);
            }
        } else {
            int16_t coarse = 0;
            uint16_t delta;
            uint32_t group;
            if (!steady && bit4) {          // 0x8AB3 -> 0x8AC1 -> 0x8ADC
                *mode = "fall";
                coarse = -0x400;
                delta = static_cast<uint16_t>(-0x40);
                group = 2;
            } else if (!steady && bit6) {   // 0x8A9E -> 0x8AED
                *mode = "rise";
                coarse = 0x400;
                delta = static_cast<uint16_t>(last ? 0x100 : 0x40);
                group = 1;
            } else if (!steady) {           // bit5：起点跟"升"走，步进跟"降"走
                *mode = "arch";
                coarse = 0x400;
                delta = static_cast<uint16_t>(-0x40);
                group = 2;
            } else {                        // 稳态但 n>1：0x8AD3 -> 0x8ADC
                *mode = "drift";
                delta = static_cast<uint16_t>(-0x40);
                group = 2;
            }

            if (coarse) word = static_cast<uint16_t>(word + coarse);
            const uint16_t before = word;

            uint32_t left = n_rec;
            while (left) {
                word = static_cast<uint16_t>(word + delta);   // 0x8B13 ADD HL,DE
                uint32_t n = left < group ? left : group;     // E190 条共享一个 index
                for (uint32_t i = 0; i < n; i++) {
                    idx->push_back(static_cast<uint16_t>((word >> 6) & 0x3FF));
                    endf->push_back(0);
                }
                left -= n;
            }
            // 0x8B3A..0x8B42：rise 不回存 (0xE181)（只回存低字节 0xE1A4），
            // 其余分支整字回存。对这两个 RAM 单元来说，等价于"保留旧高字节"。
            if (bit6) word = static_cast<uint16_t>((before & 0xFF00) | (word & 0xFF));
        }

        // 0x8B45：最后一条的 index 低字节或上 0x80（结束标志）
        endf->back() = 1;
    }
};

uint32_t PeriodSamples(uint16_t index) {
    uint64_t clocks = 64ull * (1024u - (index & 0x3FFu));
    return static_cast<uint32_t>(clocks * kSampleRate / kChipClock);
}

// ── CSM 打开之前的静态音色（§3 / §4.13）─────────────────────────────────
//
// AR = 0x1F 是 CSM 的硬要求（key-on 必须瞬时）。
// D1L / RR 在真实 ROM 里来自声部结构体（0x1195 只写了个 0x0F 的缺省），
// 我们从 YRM104 单侧拿不到它，所以这里必须自选：
//   * RR 快（如 0x0F）时，每个通道在 CSM 的一个 F0 周期内就衰减掉了，
//     波形退化成脉冲串 —— 谱里只剩 F0 的梳状谐波，共振峰不见了。
//   * RR 慢（0x00）时，正弦能撑满整个 F0 周期，CSM 的相位清零把它变成
//     "以 F0 为周期、包络在 KC 处隆起"的波形，这才是 CSM 语音的音色。
// 所以补丁取 D1L = 0（满幅保持）、RR = 0（不衰减）。
// --d1l-rr 可以把这一字节换成别的值做对照实验（默认 0x00；ROM 0x1195 写的是 0x0F，
// 用 0x0F 跑一遍就能看到共振峰消失、只剩脉冲串）。
void WriteVoicePatch(VgmWriter* vgm, uint8_t d1l_rr) {
    for (int ch = 0; ch < 8; ch++) vgm->Reg(static_cast<uint8_t>(0x20 + ch), 0xC7);
    for (int op = 0; op < 32; op++) {
        vgm->Reg(static_cast<uint8_t>(0x40 + op), 0x01);  // DT1=0, MUL=1
        vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);  // TL 全静音（0x1EAA）
        vgm->Reg(static_cast<uint8_t>(0x80 + op), 0x1F);  // KS=0, AR=31
        vgm->Reg(static_cast<uint8_t>(0xA0 + op), 0x00);  // AMS/AM off, D1R=0
        vgm->Reg(static_cast<uint8_t>(0xC0 + op), 0x00);  // DT2=0, D2R=0
        vgm->Reg(static_cast<uint8_t>(0xE0 + op), d1l_rr);  // D1L=高 4 位, RR=低 4 位
    }
    for (int ch = 0; ch < 8; ch++) vgm->Reg(static_cast<uint8_t>(0x08 + ch), 0x00);
    vgm->Reg(0x18, 0x00);  // LFO 频率
    vgm->Reg(0x19, 0x00);  // AMD
    vgm->Reg(0x1A, 0x80);  // PMD 使能位 + 深度 0
    vgm->Reg(0x1B, 0x00);  // CT / LFO 波形
    vgm->Reg(0x0F, 0x00);  // 噪声关
    vgm->Reg(0x14, 0x9F);  // CSM 开 + 应答 TA/TB + 两表 load/start
}

// 语音结束：CSM 关（0x33 = CSM bit7 清 + 清两个标志 + 不 load），
// 再把 32 个算子 TL 拉满静音，避免 RR=0 的余音拖尾。
void WriteVoiceTeardown(VgmWriter* vgm) {
    vgm->Reg(0x14, 0x33);
    for (int op = 0; op < 32; op++) vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);
    vgm->Wait(2048);
}

void Usage() {
    std::printf(
        "usage: csm2vgm [--rom YRM104.rom] [--seq B1,B2,B3,B4,B5]\n"
        "               [--p 1..24] [--s 1..8] [--v 1..8] [--d1l-rr 0x00]\n"
        "               [-o out.vgm]\n"
        "\n"
        "用 YRM-104 的音素表生成 YM2151 CSM 语音 VGM，并写同名 .csv 应然值。\n"
        "\n"
        "  --d1l-rr  E0..FF 那个字节（高 4 位 D1L、低 4 位 RR）。默认 0x00（满幅保持，\n"
        "            能听到共振峰）；换成 0x0F 就是 ROM 0x1195 的缺省值，声音会退化成\n"
        "            纯脉冲串，用来对照。\n");
}

bool WriteFile(const std::string& path, const std::vector<uint8_t>& blob) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", path.c_str());
        return false;
    }
    bool ok = std::fwrite(blob.data(), 1, blob.size(), f) == blob.size();
    std::fclose(f);
    return ok;
}

std::string Stem(const std::string& p) {
    size_t sep1 = p.find_last_of("/\\");
    size_t dot = p.find_last_of('.');
    if (dot == std::string::npos || (sep1 != std::string::npos && dot < sep1))
        return p;
    return p.substr(0, dot);
}

}  // namespace

int main(int argc, char** argv) {
    std::string rom_path = "refs/cx5m-csm/rom/YRM104.rom";
    std::string out_path = "out/cx5m/csm_say_aiueo.vgm";
    std::string seq_text = "B1,B2,B3,B4,B5";
    int p = 6, s = 5, v = 8;
    int d1l_rr = 0x00;

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (!std::strcmp(a, "-h") || !std::strcmp(a, "--help")) {
            Usage();
            return 0;
        } else if (!std::strcmp(a, "--rom") && i + 1 < argc) {
            rom_path = argv[++i];
        } else if (!std::strcmp(a, "--seq") && i + 1 < argc) {
            seq_text = argv[++i];
        } else if (!std::strcmp(a, "--p") && i + 1 < argc) {
            p = std::atoi(argv[++i]);
        } else if (!std::strcmp(a, "--s") && i + 1 < argc) {
            s = std::atoi(argv[++i]);
        } else if (!std::strcmp(a, "--v") && i + 1 < argc) {
            v = std::atoi(argv[++i]);
        } else if (!std::strcmp(a, "--d1l-rr") && i + 1 < argc) {
            d1l_rr = static_cast<int>(std::strtol(argv[++i], nullptr, 0));
        } else if (!std::strcmp(a, "-o") && i + 1 < argc) {
            out_path = argv[++i];
        } else if (a[0] == '-') {
            std::fprintf(stderr, "unknown option: %s\n", a);
            return 1;
        } else {
            out_path = a;
        }
    }

    if (p < 1 || p > 24 || s < 1 || s > 8 || v < 1 || v > 8) {
        std::fprintf(stderr, "error: --p 1..24, --s 1..8, --v 1..8\n");
        return 1;
    }

    Rom rom;
    if (!rom.Load(rom_path)) return 2;
    if (!rom.Has(0x8B89, 8) || !rom.Has(kT2Addr + 127, 1)) {
        std::fprintf(stderr, "error: %s does not look like YRM-104\n", rom_path.c_str());
        return 2;
    }

    // ── 音素序列 ────────────────────────────────────────────────────────
    std::vector<uint8_t> chars;
    {
        size_t pos = 0;
        while (pos < seq_text.size()) {
            size_t comma = seq_text.find(',', pos);
            std::string tok = seq_text.substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos);
            if (!tok.empty())
                chars.push_back(static_cast<uint8_t>(std::strtoul(tok.c_str(), nullptr, 16)));
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    if (chars.empty()) {
        std::fprintf(stderr, "error: empty --seq\n");
        return 1;
    }

    // ── char → block ────────────────────────────────────────────────────
    std::vector<uint16_t> blocks;
    for (uint8_t ch : chars) {
        uint32_t blk = 0;
        for (const CharTable& t : kTables) {
            int idx = static_cast<int>(ch) - static_cast<int>(t.base);
            if (idx < 0 || idx >= t.count) continue;
            blk = rom.w(static_cast<uint32_t>(t.addr) + 2 * idx);
            break;
        }
        if (blk == 0 || !rom.Has(blk, 8)) {
            std::fprintf(stderr, "error: char %02X has no char->block table entry\n", ch);
            return 2;
        }
        blocks.push_back(static_cast<uint16_t>(blk));
    }

    // ── block 边界：7 张表里的所有 block 地址排序后取下一个 ─────────────
    std::vector<uint16_t> all_blocks;
    for (const CharTable& t : kTables) {
        for (int i = 0; i < t.count; i++) {
            uint32_t a = rom.w(static_cast<uint32_t>(t.addr) + 2 * i);
            if (a >= kRomBase && rom.Has(a, 1)) all_blocks.push_back(static_cast<uint16_t>(a));
        }
    }
    std::sort(all_blocks.begin(), all_blocks.end());
    all_blocks.erase(std::unique(all_blocks.begin(), all_blocks.end()), all_blocks.end());

    auto frames_of = [&](uint16_t blk) {
        uint32_t end = 0;
        for (uint16_t a : all_blocks)
            if (a > blk) {
                end = a;
                break;
            }
        if (!end) end = static_cast<uint32_t>(kRomBase + rom.data.size());
        size_t bytes = end - blk;
        bytes -= bytes % 8;
        std::vector<std::vector<uint8_t>> out;
        for (size_t i = 0; i < bytes; i += 8) {
            std::vector<uint8_t> f(8);
            for (int k = 0; k < 8; k++) f[k] = rom.b(static_cast<uint32_t>(blk + i + k));
            out.push_back(f);
        }
        return out;
    };

    const uint8_t seed = rom.b(static_cast<uint32_t>(kSeedTab) + (p - 1));
    const uint8_t tb_index = rom.b(static_cast<uint32_t>(kTimerBTab) + (s - 1));
    const uint8_t bias = (v == 8) ? 0 : static_cast<uint8_t>(4 + 4 * (8 - v));

    VgmWriter vgm;
    WriteVoicePatch(&vgm, static_cast<uint8_t>(d1l_rr));

    std::vector<std::string> csv;
    csv.push_back(
        "record,phoneme,char,block,attr,frame,tl0,tl1,tl2,tl3,"
        "kc0,kc1,kc2,kc3,timerA_index,f0_hz,f1_hz,f2_hz,f3_hz,f4_hz,"
        "start_sample,period_samples,end_flag");

    Intonation into;
    uint32_t record_no = 0;

    for (size_t n = 0; n < blocks.size(); n++) {
        const uint8_t ch = chars[n];
        const uint8_t attr = ch;  // 0x80EE 把字符码原样存进 0xE1E1+i
        const uint8_t voicing = (attr & 0x40) ? 4 : 0;
        const auto frames = frames_of(blocks[n]);
        if (frames.empty()) {
            std::fprintf(stderr, "error: block %04X has no frames\n", blocks[n]);
            return 2;
        }
        const uint32_t n_rec = RecordCount(attr, frames.size());
        const bool first = (n == 0);
        const bool last = (n + 1 == blocks.size());
        const char* mode = "?";
        std::vector<uint16_t> idx;
        std::vector<uint8_t> endf;
        into.Phoneme(attr, seed, n_rec, first, last, &mode, &idx, &endf);

        for (uint32_t i = 0; i < n_rec; i++) {
            const uint16_t index = idx[i];
            const size_t fi = i < frames.size() ? i : frames.size() - 1;
            DecodedFrame d = DecodeFrame(rom, frames[fi].data(), bias, voicing);
            const uint32_t start = vgm.samples();
            const uint32_t per = PeriodSamples(index);
            const bool end_flag = endf[i] != 0;
            // 只有 4 个通道（§4.10e），所以只有 4 个共振峰
            char f1[24], f2[24], f3[24], f4[24];
            std::snprintf(f1, sizeof(f1), "%.1f", KcToHz(d.kc[0]));
            std::snprintf(f2, sizeof(f2), "%.1f", KcToHz(d.kc[1]));
            std::snprintf(f3, sizeof(f3), "%.1f", KcToHz(d.kc[2]));
            std::snprintf(f4, sizeof(f4), "%.1f", KcToHz(d.kc[3]));

            // 0x1E7A：$10 = H  → 高字节；$11 = L → 低 2 位 + 结束标志
            vgm.Reg(0x10, static_cast<uint8_t>((index >> 2) & 0xFF));
            vgm.Reg(0x11, static_cast<uint8_t>((index & 3) | (end_flag ? 0x80 : 0)));
            for (int k = 0; k < 4; k++)
                vgm.Reg(static_cast<uint8_t>(0x60 + k), d.tl[k]);  // 0x1E40 循环
            for (int k = 0; k < 4; k++)
                vgm.Reg(static_cast<uint8_t>(0x28 + k), d.kc[k]);  // 0x1E4E 循环
            vgm.Reg(0x14, 0x9F);  // 0x1E2A：应答 Timer A

            char buf[288];
            std::snprintf(
                buf, sizeof(buf),
                "%u,%zu,%02X,%04X,%02X,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.1f,"
                "%s,%s,%s,%s,%u,%u,%d",
                record_no, n, ch, blocks[n], attr, fi, d.tl[0], d.tl[1], d.tl[2], d.tl[3],
                d.kc[0], d.kc[1], d.kc[2], d.kc[3], index,
                static_cast<double>(kChipClock) / (64.0 * (1024 - index)),
                f1, f2, f3, f4,
                start, per, end_flag ? 1 : 0);
            csv.push_back(buf);

            vgm.Wait(per);
            record_no++;
        }

        // 这个音素的中段共振峰，只用于打印与 CSV 对照
        const size_t midf = frames.size() / 2;
        DecodedFrame mid = DecodeFrame(rom, frames[midf].data(), bias, voicing);
        char kc_desc_buf[96];
        std::snprintf(kc_desc_buf, sizeof(kc_desc_buf), "%.0f/%.0f/%.0f/%.0f Hz",
                      KcToHz(mid.kc[0]), KcToHz(mid.kc[1]), KcToHz(mid.kc[2]),
                      KcToHz(mid.kc[3]));
        const std::string kc_desc = kc_desc_buf;

        std::printf("  %-2zu char %02X blk %04X  %2zu frames  %3u records  %-6s  "
                    "F0 %6.1f -> %6.1f Hz  KC %s\n",
                    n, ch, blocks[n], frames.size(), n_rec, mode,
                    static_cast<double>(kChipClock) / (64.0 * (1024 - idx.front())),
                    static_cast<double>(kChipClock) / (64.0 * (1024 - idx.back())),
                    kc_desc.c_str());
    }

    WriteVoiceTeardown(&vgm);
    std::vector<uint8_t> blob = vgm.Finish();
    if (!WriteFile(out_path, blob)) return 3;

    std::string csv_path = Stem(out_path) + ".csv";
    {
        FILE* f = std::fopen(csv_path.c_str(), "wb");
        if (!f) {
            std::fprintf(stderr, "error: cannot write %s\n", csv_path.c_str());
            return 3;
        }
        for (const std::string& line : csv) {
            std::fputs(line.c_str(), f);
            std::fputc('\n', f);
        }
        std::fclose(f);
    }

    std::printf("rom      = %s\n", rom_path.c_str());
    std::printf("say      = P=%d S=%d V=%d  seed=%02X timerB=%02X tl_bias=%d  d1l_rr=%02X\n", p,
                s, v, seed, tb_index, bias, d1l_rr);
    std::printf("vgm      = %s  (%zu bytes, %u samples, %.2f s)\n", out_path.c_str(),
                blob.size(), vgm.samples(),
                vgm.samples() / static_cast<double>(kSampleRate));
    std::printf("csv      = %s  (%u records)\n", csv_path.c_str(), record_no);
    return 0;
}