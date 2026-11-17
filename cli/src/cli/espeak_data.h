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

    // 音素的发声数据地址（0 = 没有）
    size_t FmtAddr(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSoundAddr(p.program, false);
    }
    // ★ 音素用的是 FMT（共振峰帧）还是 WAV（录好的波形采样）。
    //   两者地址格式相同、但内容完全不同：WAV 块的开头是采样率/长度，
    //   按 SPECT_SEQ 读会得到 n_frames=27/30 这种越界值或 7195 Hz 这种假共振峰。
    //   清擦音 s / S / f 与塞音 t / k 在 espeak-ng 里都是 WAV，本工具改用
    //   噪声发生器近似（见 phoneme2csm 的 NoisePeriodFor）。
    bool UsesWave(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSoundAddr(p.program, true) != 0 &&
               FindSoundAddr(p.program, false) == 0;
    }
    bool HasSound(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSoundAddr(p.program, true) != 0 || FindSoundAddr(p.program, false) != 0;
    }
    bool UsesFmt(int table, int i) const {
        Phoneme p = ReadPhoneme(table, i);
        return FindSoundAddr(p.program, false) != 0;
    }

    Seq ReadSeq(size_t addr) const {
        Seq s;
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
                if (((instn & 0xf00) >> 8) == 22) return ((instn & 0xff) + 1) / 2 + 1;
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

    // sound_addr[instn_type]，instn_type: 0=FMT, 1=WAV（synthdata.c:981）
    //   sound_addr = ((instn & 0xf) << 18) + (prog[1] << 2)
    // ★ 还要跟进 `call` 指令（instn 高 4 位 = 9、instn2 = 1，见 synthdata.c:946-955）：
    //   en 表里的 `l` 自己只有一段程序，真正的 FMT 在它调用的过程里
    //   （`phoneme l → call <proc> → FMT(vowel/l2)`），不跟进就会误判成"无发声数据"。
    size_t FindSoundAddr(uint16_t program, bool want_wave) const {
        if (program == 0) return 0;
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
                return ((instn & 0xf) << 18) + (p1 << 2);
            }
            if (hi == 9 && lo == 1 && i + 1 < nwords && depth < 4) {
                // call：跳到 data = ((instn & 0xf) << 16) + prog[1]
                const unsigned data = ((instn & 0xf) << 16) + U16(phonindex_, (i + 1) * 2);
                i = data;
                depth++;
                continue;
            }
            if (instn == 0x0001) {  // RETURN
                if (depth > 0) break;  // 不再回溯：只跟进第一条 call 链
                break;
            }
            i += static_cast<size_t>(NumInstnWords(i));
        }
        return 0;
    }

    std::vector<uint8_t> phontab_, phonindex_, phondata_;
    std::vector<TableRef> tables_;
    std::vector<std::string> table_names_;
};

}  // namespace espk

#endif