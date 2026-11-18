// espeak_data.h —— 只读解析 espeak-ng 的 **已编译** 语音数据。
//
// 三个文件（都在 espeak-ng-data 目录下）：
//   phontab    音素表：u32 表数；每表 [u8 n][u8 includes][2 pad][32 name][n×PHONEME_TAB(16B)]
//   phonindex  程序码数组（u16）：PHONEME_TAB.program 是它的下标
//   phondata   前 8 字节 = 版本 + 采样率；其余按 FMT/WAV 地址索引
//
// FMT 地址处的结构是 SPECT_SEQ：
//   short length_total; u8 n_frames; u8 sqflags; frame[n_frames]
//   frame 有两种步长，由**首帧 frflags 的 FRFLAG_KLATT(0x01)** 决定：
//     44 字节（frame_t2，无 Klatt 参数）/ 64 字节（frame_t，带 Klatt 参数）
//   前 44 字节布局相同，所以字段读法不变，只是步长要选对。
//   ★ 按固定 44 字节走会把第 2 帧之后全读错（ffreq 出现 −32186 这类值）。
//
// 字段语义（wavegen.c:1250-1285）：
//   ffreq[0..6]  共振峰频率 Hz
//   fheight[0..7] 共振峰幅度（0..255，线性）
//   fwidth/fright 峰宽（×4）
//   length       该帧持续 mS
//   rms          该帧的 RMS 包络（0..255）
//
// 全部布局来自 espeak-ng 源码（refs/espeak-ng，GPL-3.0）。本文件只读文件、不调用其代码。

#ifndef VGMSTUDIO_ESPEAK_DATA_H_
#define VGMSTUDIO_ESPEAK_DATA_H_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace espk {

struct Frame {
    short frflags = 0;
    short ffreq[7] = {0, 0, 0, 0, 0, 0, 0};
    uint8_t length = 0;
    uint8_t rms = 0;
    uint8_t fheight[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    uint8_t fwidth[6] = {0, 0, 0, 0, 0, 0};
    uint8_t fright[3] = {0, 0, 0};
};

struct Seq {
    int n_frames = 0;
    bool klatt = false;
    std::vector<Frame> frames;
};

// 一条发声指令解析出来的结果（synthdata.c:981）。
//   addr  : FMT 的 SPECT_SEQ 地址，或 WAV 块的偏移
//   wave  : true = WAV（录好的采样），false = FMT（共振峰帧）
//   param : (instn >> 4) & 0xff，espeak 给这个音素写的相对音量（WAV() 的第二操作数）。
//           实际播放时 wavegen.c:1123 换算成 amp = param*32/100。
struct SoundRef {
    size_t addr = 0;
    bool wave = false;
    uint8_t param = 0;
    bool valid = false;
};

// WAV 块（synthesize.c:236-240 DoSample2）：
//   p[0..1] = 采样数据字节数（LE），p[2] = scale（0 = 16 bit），p[3] 起是数据
struct WaveInfo {
    bool ok = false;
    uint8_t scale = 0;   // 0 = 16 bit signed，其它值是 8 bit 的移位量
    uint32_t bytes = 0;  // 数据字节数
    double peak = 0.0;   // 峰值 / 32768
    double rms = 0.0;    // 有效值 / 32768
};

// 一个 WAV 的谱形状（用来给"CSM 四路载波"布置辅音的 KC 与电平）。
//   e10/e50/e90 : 累计能量到 10% / 50% / 90% 的频率（Hz），是带宽的稳健描述
//   flat        : 100..12000 Hz 的谱平坦度（0 = 纯音，1 = 白噪声）
//   band[4]     : 四个"对数四等分中心"各自 1/3 倍频程内的能量，dB 相对最大值（≤0）。
//                 这就是 ROM 那 4 路 TL 的"谱倾斜"来源：高频段能量低 → TL 更大。
// 计算方法见 Spectrum()。用分位点而不是"几个谱峰"，因为擦音本来就没有峰。
// ★ 路的数量随 --channels 变：4 = F1..F4（ch7 留给噪声），
//   8 = 八条载波（ch7 也被占，所以不能再开噪声 —— 噪声的输出混在 ch7 的 C2 上）。
//   数组固定开到 8，实际用 n 条（`band[k]` / `center[k]` 只在 k < n 时有效）。
struct WaveBand {
    static const int kMax = 8;
    bool ok = false;
    int n = 4;
    double e10 = 0.0;
    double e50 = 0.0;
    double e90 = 0.0;
    double flat = 0.0;
    double center[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};  // 各路 KC 的中心频率（Hz）
    double band[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};    // 各路相对能量（dB ≤ 0）
};

// 一条语调记录（espeak-ng-data/intonations，68 字节一条，见 synthesize.h 的 TUNE）。
// 偏移按结构体顺序逐字节读出：
//    24/25 prehead_start/end      26..29 stressed_env/drop, secondary_drop, unstressed_shape
//    30    onset                  31/32 head_start/end   33 head_last   34/35 steps/extend
//    36..41 unstr_start/end[3]（onset / head / last）
//    42..44 nucleus0 env/max/min  45..47 nucleus1 env/max/min   48/49 tail_start/end
// ★ 这些数是 **0..255 的 pitch 单位**，不是 Hz —— 由 SetPitch2()（wavegen.c:1150）
//   换算成 Hz，公式见 phoneme2csm.cpp 的 kPitchUnitBaseHz/kPitchUnitHz。
struct Tune {
    std::string name;
    int prehead_start = 0;
    int prehead_end = 0;
    int stressed_env = 0;
    int stressed_drop = 0;
    int secondary_drop = 0;
    int onset = 255;
    int head_start = 0;
    int head_end = 0;
    int head_last = 255;
    int head_max_steps = 0;
    int unstr_start[3] = {0, 0, 0};
    int unstr_end[3] = {0, 0, 0};
    int nuc0_env = 0;
    int nuc0_max = 0, nuc0_min = 0;
    int nuc1_env = 0;
    int nuc1_max = 0, nuc1_min = 0;
    int tail_start = 0, tail_end = 0;
};

// pitch 包络长度：LoadEnvelope/LoadEnvelope2 都写 ENV_LEN=128 字节（synthesize.h:452）
static const size_t kEnvLen = 128;

struct Phoneme {
    uint32_t mnemonic = 0;
    uint32_t phflags = 0;
    uint16_t program = 0;
    uint8_t code = 0;
    uint8_t type = 0;      // 0 pause / 1 stress / 2 vowel / 3 liquid / 4 stop
                           // 5 vstop / 6 fricative / 7 vfricative / 8 nasal
    uint8_t start_type = 0;
    uint8_t end_type = 0;
    uint8_t std_length = 0;
    uint8_t length_mod = 0;

    std::string Name() const {
        std::string s;
        for (int i = 0; i < 4; i++) {
            char c = static_cast<char>((mnemonic >> (i * 8)) & 0xFF);
            if (c == 0) break;
            s.push_back(c);
        }
        return s;
    }
};

inline const char* TypeName(uint8_t t) {
    switch (t) {
        case 0: return "pause";
        case 1: return "stress";
        case 2: return "vowel";
        case 3: return "liquid";
        case 4: return "stop";
        case 5: return "vstop";
        case 6: return "fricative";
        case 7: return "vfricative";
        case 8: return "nasal";
        default: return "other";
    }
}

// 是否为"能发出声"的段（用于决定要不要噪声/静音）
inline bool IsFricative(uint8_t t) { return t == 6 || t == 7; }
inline bool IsStop(uint8_t t) { return t == 4 || t == 5; }
inline bool IsVowel(uint8_t t) { return t == 2; }

class Data {
public:
    bool Load(const std::string& dir) {
        if (!ReadAll(dir + "/phontab", &phontab_)) return false;
        if (!ReadAll(dir + "/phonindex", &phonindex_)) return false;
        if (!ReadAll(dir + "/phondata", &phondata_)) return false;
        ParseTables();
        return !tables_.empty();
    }

    size_t phondata_size() const { return phondata_.size(); }
    uint32_t version() const { return U32(phondata_, 0); }
    uint32_t samplerate() const { return U32(phondata_, 4); }

    const std::vector<std::string>& table_names() const { return table_names_; }
    int table_index(const std::string& name) const {
        for (size_t i = 0; i < table_names_.size(); i++)
            if (table_names_[i] == name) return static_cast<int>(i);
        return -1;
    }

    int phoneme_count(int table) const {
        return (table >= 0 && table < static_cast<int>(tables_.size())) ? tables_[table].n : 0;
    }

    Phoneme Get(int table, int i) const { return ReadPhoneme(table, i); }

    // ★ 音素表有 includes 链，而且字段是 **1-based**（synthdata.c:363
    //   `SetUpPhonemeTable(includes - 1)`）：本文件存的 2 表示"再包含表 #1"。
    //   en / cmn / ja 的 includes 都是 2 ⇒ 先并 base1(#1)，base1 的 includes 是 1
    //   ⇒ 再并 base(#0)。h / w / j / r / l 全在 base1，不在本表里。
    int table_of_name(const std::string& name) const { return table_index(name); }

    int includes_of(int table) const {
        if (table < 0 || table >= static_cast<int>(tables_.size())) return -1;
        const int inc = tables_[table].includes;
        return inc > 0 ? inc - 1 : -1;
    }

    // 在 table 及其 includes 链里按名字找音素，返回 {table, index}
    bool FindByName(int table, const std::string& name, int* out_table, int* out_index) const {
        for (int guard = 0; guard < 8 && table >= 0; guard++) {
            const int n = phoneme_count(table);
            for (int i = 0; i < n; i++) {
                if (ReadPhoneme(table, i).Name() == name) {
                    if (out_table) *out_table = table;
                    if (out_index) *out_index = i;
                    return true;
                }
            }
            table = includes_of(table);
        }
        return false;
    }

    // 本表 + includes 链的全部音素（名字不重复，本表优先）
    std::vector<std::pair<std::string, std::pair<int, int>>> AllPhonemes(int table) const {
        std::vector<std::pair<std::string, std::pair<int, int>>> out;
        for (int guard = 0; guard < 8 && table >= 0; guard++) {
            const int n = phoneme_count(table);
            for (int i = 0; i < n; i++) {
                const std::string nm = ReadPhoneme(table, i).Name();
                if (nm.empty()) continue;
                bool dup = false;
                for (const auto& e : out)
                    if (e.first == nm) {
                        dup = true;
                        break;
                    }
                if (!dup) out.push_back({nm, {table, i}});
            }
            table = includes_of(table);
        }
        return out;
    }

    // 音素的发声数据（FMT 或 WAV）
    SoundRef FindSound(uint16_t program, bool want_wave) const {
        if (program == 0) return {};
        const unsigned want_hi = want_wave ? 12u : 11u;
        const size_t nwords = phonindex_.size() / 2;
        size_t i = program;
        int depth = 0;
        for (int guard = 0; guard < 8192; guard++) {
            if (i >= nwords) break;
            unsigned instn = U16(phonindex_, i * 2);
            unsigned hi = instn >> 12;
            unsigned lo = (instn >> 8) & 0xf;
            if (hi == want_hi) {
                if (i + 1 >= nwords) break;
                unsigned p1 = U16(phonindex_, (i + 1) * 2);
                SoundRef r;
                r.valid = true;
                r.wave = want_wave;
                r.addr = ((instn & 0xf) << 18) + (p1 << 2);
                r.param = static_cast<uint8_t>((instn >> 4) & 0xff);
                return r;
            }
            if (hi == 9 && lo == 1 && i + 1 < nwords && depth < 4) {
                const unsigned data = ((instn & 0xf) << 16) + U16(phonindex_, (i + 1) * 2);
                i = data;
                depth++;
                continue;
            }
            if (instn == 0x0001) break;  // RETURN
            i += static_cast<size_t>(NumInstnWords(i));
        }
        return {};
    }

    // 音素的发声数据地址（0 = 没有）
    size_t FmtAddr(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSound(p.program, false).addr;
    }
    // ★ 音素用的是 FMT（共振峰帧）还是 WAV（录好的波形采样）。
    //   两者地址格式相同、但内容完全不同：WAV 块的开头是采样率/长度，
    //   按 SPECT_SEQ 读会得到 n_frames=27/30 这种越界值或 7195 Hz 这种假共振峰。
    //   清擦音 s / S / f 与塞音 t / k 在 espeak-ng 里都是 WAV，本工具改用
    //   噪声发生器近似（见 phoneme2csm 的 NoisePeriodFor）。
    bool UsesWave(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSound(p.program, true).valid && !FindSound(p.program, false).valid;
    }
    bool HasSound(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSound(p.program, true).valid || FindSound(p.program, false).valid;
    }
    bool UsesFmt(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSound(p.program, false).valid;
    }

    // 音素的 WAV 块（没有就是 ok=false），顺带给出该指令的音量参数
    WaveInfo Wave(int table, int i, uint8_t* param) const {
        Phoneme p = ReadPhoneme(table, i);
        SoundRef r = FindSound(p.program, true);
        if (param) *param = r.param;
        if (!r.valid) return {};
        return ReadWave(r.addr);
    }

    // 音素 WAV 的谱形状（无 WAV 时 ok=false）。bands = 要布几路（4 或 8）。
    WaveBand WaveSpectrum(int table, int i, int bands = 4) const {
        Phoneme p = ReadPhoneme(table, i);
        SoundRef r = FindSound(p.program, true);
        if (!r.valid) return {};
        return Spectrum(r.addr, bands);
    }

    // WAV 块（synthesize.c:236-240 DoSample2）：
    //   p[0..1] = 数据字节数（LE），p[2] = scale（0 = 16 bit），p[3] 起是采样
    // 这里只算峰值与有效值，用来给"这个擦音到底该多响"提供源码级依据。
    WaveInfo ReadWave(size_t addr) const {
        WaveInfo w;
        if (addr + 4 > phondata_.size()) return w;
        w.scale = phondata_[addr + 2];
        w.bytes = static_cast<uint32_t>(phondata_[addr]) |
                  (static_cast<uint32_t>(phondata_[addr + 1]) << 8);
        const size_t base = addr + 4;
        if (w.bytes == 0 || base + w.bytes > phondata_.size()) return w;
        double sum2 = 0.0;
        size_t n = 0;
        double peak = 0.0;
        for (size_t i = 0; i + 1 < w.bytes; i += 2) {
            int v;
            if (w.scale == 0) {
                v = static_cast<int16_t>(phondata_[base + i] |
                                         (phondata_[base + i + 1] << 8));
            } else {
                v = static_cast<int8_t>(phondata_[base + i]) * w.scale;
            }
            const double a = std::fabs(static_cast<double>(v)) / 32768.0;
            if (a > peak) peak = a;
            sum2 += a * a;
            n++;
        }
        w.peak = peak;
        w.rms = n ? std::sqrt(sum2 / static_cast<double>(n)) : 0.0;
        w.ok = n > 0;
        return w;
    }

    // 一个 WAV 的谱形状：累计能量分位点 + 平坦度。
    // ★ 只读 espeak 的数据，不做任何"猜测"。数据用来给合成侧定"这条擦音的
    //   能量该从哪 Hz 起到哪 Hz 止"，替代原来"一律用 ch7 噪声"的粗放做法。
    WaveBand Spectrum(size_t addr, int bands = 4) const {
        WaveBand b;
        if (addr + 4 > phondata_.size()) return b;
        const uint8_t scale = phondata_[addr + 2];
        const uint32_t bytes = static_cast<uint32_t>(phondata_[addr]) |
                               (static_cast<uint32_t>(phondata_[addr + 1]) << 8);
        const size_t base = addr + 4;
        if (bytes == 0 || base + bytes > phondata_.size()) return b;

        std::vector<double> x;
        x.reserve(bytes);
        if (scale == 0) {
            for (size_t i = 0; i + 1 < bytes; i += 2)
                x.push_back(static_cast<int16_t>(phondata_[base + i] |
                                                 (phondata_[base + i + 1] << 8)) /
                            32768.0);
        } else {
            for (size_t i = 0; i < bytes; i++)
                x.push_back(static_cast<int8_t>(phondata_[base + i]) * scale / 32768.0);
        }
        if (x.size() < 64) return b;
        const double rate = samplerate() > 0 ? static_cast<double>(samplerate()) : 22050.0;

        // 只用后半段（避开起止的淡入淡出）；窗长随样本数退到 256 点也照算
        // —— 1.2 ms 的 /k/ burst 只有 130 个样本，早先的门槛（<256 直接放弃）
        // 会让 /h/ /k/ 这类短促辅音拿不到谱形，无噪声模式下就变成哑音。
        const size_t from = x.size() / 4;
        size_t n = 1024;
        while (n * 2 <= (x.size() - from) && n < 8192) n *= 2;
        if (n > (x.size() - from)) n = 64;
        std::vector<double> acc(n / 2, 0.0);
        std::vector<double> re(n), im(n);
        int used = 0;
        for (size_t s = from; s + n <= x.size(); s += n / 2) {
            for (size_t i = 0; i < n; i++) {
                re[i] = x[s + i] * (0.5 - 0.5 * std::cos(2.0 * kPi_ * i / (n - 1)));
                im[i] = 0.0;
            }
            FftInPlace(&re, &im);
            for (size_t i = 0; i < n / 2; i++) acc[i] += re[i] * re[i] + im[i] * im[i];
            used++;
        }
        if (!used) return b;

        const double bin_hz = rate / static_cast<double>(n);
        double tot = 0.0;
        for (size_t i = 1; i < acc.size(); i++) {
            const double f = static_cast<double>(i) * bin_hz;
            if (f >= 100.0 && f <= 12000.0) tot += acc[i];
        }
        if (tot <= 0.0) return b;
        double run = 0.0;
        std::vector<double> q;
        double qsum = 0.0;
        for (size_t i = 1; i < acc.size(); i++) {
            const double f = static_cast<double>(i) * bin_hz;
            if (f < 100.0) continue;
            if (f > 12000.0) break;
            run += acc[i];
            if (b.e10 == 0.0 && run >= 0.10 * tot) b.e10 = f;
            if (b.e50 == 0.0 && run >= 0.50 * tot) b.e50 = f;
            if (b.e90 == 0.0 && run >= 0.90 * tot) b.e90 = f;
            q.push_back(acc[i] + 1e-30);
            qsum += acc[i];
        }
        if (!q.empty()) {
            double lg = 0.0;
            for (double v : q) lg += std::log(v);
            const double am = qsum / static_cast<double>(q.size());
            b.flat = am > 0.0 ? std::exp(lg / static_cast<double>(q.size())) / am : 0.0;
        }
        b.n = std::clamp(bands, 1, WaveBand::kMax);
        b.ok = b.e10 > 0.0 && b.e50 > 0.0 && b.e90 > 0.0;
        if (!b.ok) return b;

        // ★ 四路布点 + 谱倾斜（ROM 的辅音就是这么做的：同一批 4 路载波，
        //   谁高频谁轻）。中心取 e10..e90 的对数四等分中点：
        //       lo·(hi/lo)^((k+0.5)/4),  k=0..3
        //   跨度不足一个八度时强制拉到 2 倍 —— espeak 的 /h/ e10=e90≈108 Hz，
        //   不强制的话四路会挤在同一个半音上。
        double lo = std::max(120.0, b.e10);
        double hi = std::min(9000.0, b.e90);
        // ★ KC 的上限是 4.19 kHz（oct 7 的 B）。/s/ 的 e10..e90 是 4264…7903 Hz，
        //   四路会被全部夹到上限、变成"四个一模一样的高音"——整条 /s/ 塌成
        //   一个 4.19 kHz 的哨音，谱上没有四路布点（wavcheck 的周期相关性也掉到 0.43）。
        //   处理办法是 **保比例压缩** 而不是整体平移：把上沿压到 4.19 kHz，
        //   下沿按原来的带宽比例反推（lo = hi·e10/e90）。
        //     /s/  4264…7903 → 2262…4190      /S/ 2444…6105 → 1676…4190
        //     /f/  1475…8215 →  752…4190      /h/ 不用压
        //   这样 /s/ 的下沿仍在 2.2 kHz 以上（"嘶"），/f/ 仍是最宽的一条，
        //   相对关系与 espeak 的原始谱一致。
        constexpr double kKcCeilingHz = 4190.0;
        if (hi > kKcCeilingHz) {
            const double ratio = hi / lo;
            hi = kKcCeilingHz;
            lo = std::max(120.0, hi / std::max(1.05, ratio));
        }
        if (hi < lo * 2.0) hi = lo * 2.0;
        const int bands_n = std::clamp(b.n, 1, WaveBand::kMax);
        for (int k = 0; k < bands_n; k++) {
            const double u = (k + 0.5) / bands_n;
            b.center[k] = lo * std::pow(hi / lo, u);
        }
        // 每路能量：中心上下 1/6 倍频程（≈ 一个 1/3 倍频程带）内的功率和
        double e[WaveBand::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (size_t i = 1; i < acc.size(); i++) {
            const double f = static_cast<double>(i) * bin_hz;
            if (f < 100.0 || f > 12000.0) continue;
            for (int k = 0; k < bands_n; k++) {
                if (f >= b.center[k] * 0.9441 && f <= b.center[k] * 1.0595) e[k] += acc[i];
            }
        }
        double emax = 0.0;
        for (int k = 0; k < bands_n; k++) emax = std::max(emax, e[k]);
        for (int k = 0; k < bands_n; k++) {
            // ★ 完全没能量的一段写 −120 dB（而不是 −40）：下游据此判"死带"，
            //   直接把这一路关掉、不参与功率分摊，否则它会白分走一份目标功率，
            //   把其余活路一起压轻（--channels 8 时 F7 就是典型）。
            if (emax <= 0.0 || e[k] <= 0.0) b.band[k] = -120.0;
            else b.band[k] = 10.0 * std::log10(e[k] / emax);
        }
        return b;
    }

    // ── 语调表（espeak-ng-data/intonations）──────────────────────────────
    // 68 字节一条，n_tunes = 文件长度 / sizeof(TUNE)（synthdata.c:129）。
    // 非声调语言（en/ja）的音高**只**来自这张表 + CalcPitches()，我们拿它
    // 复现 espeak 自己的句调；声调语言（cmn）走 CalcPitches_Tone()，
    // 每个字的音高来自 Tone() 的 pitch 包络（见 PitchEnv），不是这张表。
    bool LoadIntonations(const std::string& dir) {
        std::vector<uint8_t> b;
        if (!ReadAll(dir + "/intonations", &b)) return false;
        const size_t kTuneSize = 68;
        for (size_t o = 0; o + kTuneSize <= b.size(); o += kTuneSize) {
            Tune t;
            const char* nm = reinterpret_cast<const char*>(&b[o]);
            t.name.assign(nm, strnlen(nm, 12));
            t.prehead_start = b[o + 24];
            t.prehead_end = b[o + 25];
            t.stressed_env = b[o + 26];
            t.stressed_drop = b[o + 27];
            t.secondary_drop = b[o + 28];
            t.onset = b[o + 30];
            t.head_start = b[o + 31];
            t.head_end = b[o + 32];
            t.head_last = b[o + 33];
            t.head_max_steps = b[o + 34];
            for (int k = 0; k < 3; k++) {
                t.unstr_start[k] = static_cast<int8_t>(b[o + 36 + k]);
                t.unstr_end[k] = static_cast<int8_t>(b[o + 39 + k]);
            }
            t.nuc0_env = b[o + 42];
            t.nuc0_max = b[o + 43];
            t.nuc0_min = b[o + 44];
            t.nuc1_env = b[o + 45];
            t.nuc1_max = b[o + 46];
            t.nuc1_min = b[o + 47];
            t.tail_start = b[o + 48];
            t.tail_end = b[o + 49];
            tunes_.push_back(t);
        }
        return !tunes_.empty();
    }
    const std::vector<Tune>& tunes() const { return tunes_; }
    int tune_index(const std::string& name) const {
        for (size_t i = 0; i < tunes_.size(); i++)
            if (tunes_[i].name == name) return static_cast<int>(i);
        return -1;
    }

    // 音素的 pitch 包络（Tone(...) / PitchEnv(...) 里那个文件，128 字节 0..255）。
    // 编译时 LoadEnvelope2 已经把 ENVELOPE 文本插值成 128 个字节，这里直接读。
    // ★ 包络第 i 项是 0..255 的 pitch 单位，配合 pitch1/pitch2 决定这一段的音高曲线
    //   （见 SetPitch/SetPitch2 与 DoPitch）。
    std::vector<uint8_t> PitchEnv(uint16_t program) const {
        std::vector<uint8_t> out;
        if (program == 0) return out;
        const size_t nwords = phonindex_.size() / 2;
        size_t i = program;
        int depth = 0;
        for (int guard = 0; guard < 8192; guard++) {
            if (i >= nwords) break;
            const unsigned instn = U16(phonindex_, i * 2);
            const unsigned hi = instn >> 12;
            const unsigned lo = (instn >> 8) & 0xf;
            if (hi == 9 && lo == 2) {  // i_PITCHENV
                if (i + 1 >= nwords) break;
                const size_t addr = ((instn & 0xf) << 16) + U16(phonindex_, (i + 1) * 2);
                if (addr + kEnvLen <= phondata_.size())
                    out.assign(phondata_.begin() + addr, phondata_.begin() + addr + kEnvLen);
                return out;
            }
            if (hi == 9 && lo == 1 && i + 1 < nwords && depth < 4) {
                i = ((instn & 0xf) << 16) + U16(phonindex_, (i + 1) * 2);
                depth++;
                continue;
            }
            if (instn == 0x0001) break;
            i += static_cast<size_t>(NumInstnWords(i));
        }
        return out;
    }

    Seq ReadSeq(size_t addr) const {        Seq s;
        if (addr + 4 > phondata_.size()) return s;
        s.n_frames = phondata_[addr + 2];
        if (s.n_frames <= 0 || s.n_frames > 25) {
            s.n_frames = 0;
            return s;
        }
        size_t o = addr + 4;
        if (o + 2 > phondata_.size()) return s;
        short first = static_cast<short>(phondata_[o] | (phondata_[o + 1] << 8));
        s.klatt = (first & 0x01) != 0;
        const size_t stride = s.klatt ? 64 : 44;
        for (int k = 0; k < s.n_frames; k++) {
            if (o + stride > phondata_.size()) break;
            s.frames.push_back(ReadFrame(&phondata_[o]));
            o += stride;
        }
        return s;
    }

private:
    static constexpr double kPi_ = 3.14159265358979323846;

    static void FftInPlace(std::vector<double>* re, std::vector<double>* im) {
        const size_t n = re->size();
        for (size_t i = 1, j = 0; i < n; i++) {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap((*re)[i], (*re)[j]);
                std::swap((*im)[i], (*im)[j]);
            }
        }
        for (size_t len = 2; len <= n; len <<= 1) {
            const double ang = -2.0 * kPi_ / static_cast<double>(len);
            for (size_t i = 0; i < n; i += len) {
                for (size_t k = 0; k < len / 2; k++) {
                    const double wr = std::cos(ang * k), wi = std::sin(ang * k);
                    const double ur = (*re)[i + k], ui = (*im)[i + k];
                    const double vr = (*re)[i + k + len / 2] * wr - (*im)[i + k + len / 2] * wi;
                    const double vi = (*re)[i + k + len / 2] * wi + (*im)[i + k + len / 2] * wr;
                    (*re)[i + k] = ur + vr;
                    (*im)[i + k] = ui + vi;
                    (*re)[i + k + len / 2] = ur - vr;
                    (*im)[i + k + len / 2] = ui - vi;
                }
            }
        }
    }

    struct TableRef {
        size_t off;  // PHONEME_TAB 数组在 phontab 里的偏移
        int n;
        int includes;
    };

    static const size_t kPhonemeSize = 16;

    static bool ReadAll(const std::string& path, std::vector<uint8_t>* out) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (n <= 0) {
            std::fclose(f);
            return false;
        }
        out->resize(static_cast<size_t>(n));
        size_t got = std::fread(out->data(), 1, out->size(), f);
        std::fclose(f);
        return got == out->size();
    }

    static uint16_t U16(const std::vector<uint8_t>& b, size_t o) {
        return static_cast<uint16_t>(b[o] | (b[o + 1] << 8));
    }
    static uint32_t U32(const std::vector<uint8_t>& b, size_t o) {
        return static_cast<uint32_t>(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) |
                                     (static_cast<uint32_t>(b[o + 3]) << 24));
    }

    void ParseTables() {
        if (phontab_.size() < 4) return;
        int ntabs = static_cast<int>(U32(phontab_, 0));
        if (ntabs <= 0 || ntabs > 400) ntabs = phontab_[0];
        size_t p = 4;
        for (int i = 0; i < ntabs; i++) {
            if (p + 4 + 32 > phontab_.size()) break;
            int n = phontab_[p];
            int inc = phontab_[p + 1];
            TableRef t{p + 4 + 32, n, inc};
            const char* nm = reinterpret_cast<const char*>(&phontab_[p + 4]);
            table_names_.push_back(std::string(nm, strnlen(nm, 32)));
            tables_.push_back(t);
            p = t.off + static_cast<size_t>(n) * kPhonemeSize;
        }
    }

    Phoneme ReadPhoneme(int table, int i) const {
        Phoneme ph;
        if (table < 0 || table >= static_cast<int>(tables_.size())) return ph;
        const TableRef& t = tables_[table];
        if (i < 0 || i >= t.n) return ph;
        size_t o = t.off + static_cast<size_t>(i) * kPhonemeSize;
        if (o + kPhonemeSize > phontab_.size()) return ph;
        ph.mnemonic = U32(phontab_, o + 0);
        ph.phflags = U32(phontab_, o + 4);
        ph.program = U16(phontab_, o + 8);
        ph.code = phontab_[o + 10];
        ph.type = phontab_[o + 11];
        ph.start_type = phontab_[o + 12];
        ph.end_type = phontab_[o + 13];
        ph.std_length = phontab_[o + 14];
        ph.length_mod = phontab_[o + 15];
        return ph;
    }

    Frame ReadFrame(const uint8_t* p) const {
        Frame f;
        f.frflags = static_cast<short>(p[0] | (p[1] << 8));
        for (int i = 0; i < 7; i++)
            f.ffreq[i] = static_cast<short>(p[2 + i * 2] | (p[3 + i * 2] << 8));
        size_t o = 16;
        f.length = p[o + 0];
        f.rms = p[o + 1];
        std::memcpy(f.fheight, p + o + 2, 8);
        std::memcpy(f.fwidth, p + o + 10, 6);
        std::memcpy(f.fright, p + o + 16, 3);
        return f;
    }

    // 指令长度，照 synthdata.c 的 NumInstnWords()。
    int NumInstnWords(size_t i) const {
        static const char n_words[16] = {0, 1, 0, 0, 1, 1, 0, 1, 1, 2, 4, 0, 0, 0, 0, 0};
        unsigned instn = U16(phonindex_, i * 2);
        int type = instn >> 12;
        if (n_words[type] > 0) return n_words[type];
        switch (type) {
            case 0:
                // ★ i_IPA_NAME = 0x0d（synthesize.h:279），不是 22。写错会少算指令长度：
                //   ja 的 `a` 程序开头是 `0d02 c3a4`（IPA "ä" 两个字节），按 1 词前进
                //   就会落在 `c3a4` 上 —— 高 4 位 12 = WAV，于是把整个元音当成采样块，
                //   报出"uses WAV sample @ 1228800"这种假地址，日语听起来全错。
                if (((instn & 0xf00) >> 8) == 0x0d) return ((instn & 0xff) + 1) / 2 + 1;
                return 1;
            case 6: {
                int type2 = (instn & 0xf00) >> 9;
                return (type2 == 5 || type2 == 6) ? 12 : 1;
            }
            case 2:
            case 3: {
                int n = instn & 0x0f00;
                return (n == 0x600 || n == 0x0d00) ? 2 : 1;
            }
            default: {
                if (i + 2 >= phonindex_.size() / 2) return 1;
                unsigned instn2 = U16(phonindex_, (i + 2) * 2);
                if ((instn2 >> 12) == 0xf) return 4;
                if (instn2 == 0x0002) return 3;
                return 2;
            }
        }
    }

    std::vector<uint8_t> phontab_, phonindex_, phondata_;
    std::vector<TableRef> tables_;
    std::vector<std::string> table_names_;
    std::vector<Tune> tunes_;
};

}  // namespace espk

#endif