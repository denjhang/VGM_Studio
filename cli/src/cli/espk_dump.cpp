// espk_dump —— 把 espeak-ng 的 **已编译** 语音数据（phontab / phonindex / phondata）
// 读成文本：音素名 → frame_t 序列（ffreq / fheight / fwidth / fright / length / rms）。
//
// 为什么读已编译数据而不是 phsource/*：
//   phsource 里的音素定义是脚本（phoneme / FMT / Tone / ...），而 FMT 指向的
//   vowel/a、vwl_zh/a_n 等文件是 **SPECTSEQ 二进制帧序列**（含 IEEE 80 位 double、
//   9 个峰的 freq/height/width/right）。解析脚本 + 解析 SPECTSEQ 是两套活儿。
//   直接读 espeak-ng 自己编译出来的 phontab/phonindex/phondata 只要一套：
//   音素表 + 程序码 + 帧结构都在里面，且与引擎实际发声逐字节一致。
//
// 布局全部照 espeak-ng 源码（GPL-3.0，见 refs/espeak-ng）：
//   phontab    : 4 字节头（[0]=表数，+4 起每表 4 字节 {n_phonemes, includes, pad, pad}
//                + 32 字节名字 + n_phonemes × PHONEME_TAB(12 字节)）
//   phonindex  : unsigned short 数组，PHONEME_TAB.program 是它的下标
//   phondata   : 前 8 字节 version+samplerate，其余按 sound_addr 索引；
//                sound_addr(=FMT) 处是 SPECT_SEQ {short length_total; u8 n_frames;
//                u8 sqflags; frame_t2 frame[n_frames]}，frame_t2 44 字节。
//
// 用法：
//   espk_dump <data-dir> list                    列出所有音素表
//   espk_dump <data-dir> phonemes <table>        某个表的全部音素
//   espk_dump <data-dir> frames <table> <phname> 某个音素的帧序列
//   espk_dump <data-dir> csv <table> <out.csv>   整个表的音素+帧 → CSV
//
// data-dir 就是含 phontab/phonindex/phondata 的目录
// （本项目里是 refs/espeak-ng/build/espeak-ng-data）。

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> g_phontab, g_phonindex, g_phondata;

bool ReadAll(const std::string& path, std::vector<uint8_t>* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        std::fprintf(stderr, "error: cannot open %s\n", path.c_str());
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out->resize(static_cast<size_t>(n));
    size_t got = std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
    if (got != out->size()) {
        std::fprintf(stderr, "error: short read on %s\n", path.c_str());
        return false;
    }
    return true;
}

uint16_t U16(const std::vector<uint8_t>& b, size_t o) {
    return static_cast<uint16_t>(b[o] | (b[o + 1] << 8));
}
uint32_t U32(const std::vector<uint8_t>& b, size_t o) {
    return static_cast<uint32_t>(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) |
                                (static_cast<uint32_t>(b[o + 3]) << 24));
}

// PHONEME_TAB 是 16 字节（phoneme.h）：
//   u32 mnemonic; u32 phflags; u16 program;
//   u8 code; u8 type; u8 start_type; u8 end_type; u8 std_length; u8 length_mod;
// 4+4+2+6 = 16。phontab 的布局是：u32 表数；每表 [u8 n][u8 includes][2 pad][32 name][n×16]。
const size_t kPhonemeTabSize = 16;

struct PhonemeTab {
    uint32_t mnemonic;    // 最多 4 字符，小端首字符
    uint32_t phflags;     // bits16-19 = 发音部位
    uint16_t program;     // phonindex 下标
    uint8_t code;
    uint8_t type;         // phVOWEL/phSTOP/...
    uint8_t start_type;
    uint8_t end_type;
    uint8_t std_length;
    uint8_t length_mod;
};

const char* TypeName(uint8_t t) {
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
        case 9: return "vowel2";
        case 10: return "schwa";
        case 11: return "diphthong";
        default: return "?";
    }
}

std::string Mnemonic(uint32_t m) {
    std::string s;
    for (int i = 0; i < 4; i++) {
        char c = static_cast<char>((m >> (i * 8)) & 0xFF);
        if (c == 0) break;
        s.push_back(c);
    }
    return s;
}

struct Table {
    std::string name;
    size_t data_off;  // PHONEME_TAB 数组在 phontab 里的偏移
    int n;
};

std::vector<Table> ParseTables() {
    std::vector<Table> out;
    if (g_phontab.size() < 4) return out;
    int ntabs = static_cast<int>(U32(g_phontab, 0));
    size_t p = 4;
    for (int i = 0; i < ntabs; i++) {
        if (p + 4 + 32 > g_phontab.size()) break;
        int n = g_phontab[p];
        Table t;
        t.name.assign(reinterpret_cast<const char*>(&g_phontab[p + 4]),
                      strnlen(reinterpret_cast<const char*>(&g_phontab[p + 4]), 32));
        t.data_off = p + 4 + 32;
        t.n = n;
        out.push_back(t);
        p = t.data_off + static_cast<size_t>(n) * kPhonemeTabSize;
    }
    return out;
}

PhonemeTab ReadPh(const Table& t, int i) {
    size_t o = t.data_off + static_cast<size_t>(i) * kPhonemeTabSize;
    PhonemeTab ph{};
    ph.mnemonic = U32(g_phontab, o + 0);
    ph.phflags = U32(g_phontab, o + 4);
    ph.program = U16(g_phontab, o + 8);
    ph.code = g_phontab[o + 10];
    ph.type = g_phontab[o + 11];
    ph.start_type = g_phontab[o + 12];
    ph.end_type = g_phontab[o + 13];
    ph.std_length = g_phontab[o + 14];
    ph.length_mod = g_phontab[o + 15];
    return ph;
}

// ── frame_t2（44 字节，见 src/libespeak-ng/synthesize.h）──
struct Frame {
    short frflags;
    short ffreq[7];
    uint8_t length;
    uint8_t rms;
    uint8_t fheight[8];
    uint8_t fwidth[6];
    uint8_t fright[3];
    uint8_t bw[4];
    uint8_t klattp[5];
};

Frame ReadFrame2(const uint8_t* p) {
    Frame f{};
    f.frflags = static_cast<short>(p[0] | (p[1] << 8));
    for (int i = 0; i < 7; i++) f.ffreq[i] = static_cast<short>(p[2 + i * 2] | (p[3 + i * 2] << 8));
    size_t o = 2 + 14;
    f.length = p[o + 0];
    f.rms = p[o + 1];
    std::memcpy(f.fheight, p + o + 2, 8);
    std::memcpy(f.fwidth, p + o + 10, 6);
    std::memcpy(f.fright, p + o + 16, 3);
    std::memcpy(f.bw, p + o + 19, 4);
    std::memcpy(f.klattp, p + o + 23, 5);
    return f;
}

// 帧序列：SPECT_SEQ { short length_total; u8 n_frames; u8 sqflags; frame[] }
// ★ 帧有两种布局，由 **首帧的 FRFLAG_KLATT(0x01)** 决定（synthdata.c:245-258）：
//     frame_t2 = 44 字节（无 klatt 参数）
//     frame_t  = 64 字节（带 klattp2/klatt_ap/klatt_bp/spare）
//   前 44 字节的布局完全相同，所以步长必须按旗标选，字段读法不用变。
//   按固定 44 字节走会把第 2 帧之后全部读错（ffreq 出现 -32186 这种值）。
struct Seq {
    int n_frames = 0;
    std::vector<Frame> frames;
    bool klatt = false;
};

Seq ReadSeq(size_t addr) {
    Seq s;
    if (addr + 4 > g_phondata.size()) return s;
    s.n_frames = g_phondata[addr + 2];
    if (s.n_frames <= 0 || s.n_frames > 25) return s;
    size_t o = addr + 4;
    // 首帧旗标决定步长
    short first_flags = static_cast<short>(g_phondata[o] | (g_phondata[o + 1] << 8));
    s.klatt = (first_flags & 0x01) != 0;
    const size_t stride = s.klatt ? 64 : 44;
    for (int i = 0; i < s.n_frames; i++) {
        if (o + stride > g_phondata.size()) break;
        s.frames.push_back(ReadFrame2(&g_phondata[o]));
        o += stride;
    }
    return s;
}

// 指令长度表，照 src/libespeak-ng/synthdata.c 的 NumInstnWords()。
int NumInstnWords(size_t i) {
    static const char n_words[16] = {0, 1, 0, 0, 1, 1, 0, 1, 1, 2, 4, 0, 0, 0, 0, 0};
    unsigned instn = U16(g_phonindex, i * 2);
    int type = instn >> 12;
    if (n_words[type] > 0) return n_words[type];
    switch (type) {
        case 0:
            // 同上：i_IPA_NAME 是 0x0d（synthesize.h:279）。写成 22 会让跟随 IPA
            // 字串做 1 词前进，ja 的元音 `a`/`e`/`o` 就会被误判成 WAV 采样块。
            if (((instn & 0xf00) >> 8) == 0x0d) {
                int n = ((instn & 0xff) + 1) / 2;
                return n + 1;
            }
            return 1;
        case 6: {
            int type2 = (instn & 0xf00) >> 9;
            if (type2 == 5 || type2 == 6) return 12;
            return 1;
        }
        case 2:
        case 3: {
            int n = instn & 0x0f00;
            if (n == 0x600 || n == 0x0d00) return 2;
            return 1;
        }
        default: {
            if (i + 2 >= g_phonindex.size() / 2) return 1;
            unsigned instn2 = U16(g_phonindex, (i + 2) * 2);
            if ((instn2 >> 12) == 0xf) return 4;
            if (instn2 == 0x0002) return 3;  // INSTN_CONTINUE
            return 2;
        }
    }
}

// 找音素的发声数据地址。取第一条 FMT(instn 高 4 位=11) 或 WAV(=12) 指令：
// 地址编码（synthdata.c:981）：sound_addr = ((instn & 0xf) << 18) + (prog[1] << 2)。
// ★ 两者格式相同但内容完全不同：FMT 是 SPECT_SEQ 共振峰帧，WAV 是录好的采样块
//   （开头是采样率/长度）。把 WAV 块按 SPECT_SEQ 读会得到 n_frames=27/30 或
//   7195 Hz 这种假共振峰 —— espeak-ng 里 s/S/f/t/k 全是 WAV。
//   所以这里返回 (地址, 是否 WAV)，调用方必须区分。
struct SoundRef {
    size_t addr = 0;
    bool wave = false;
    uint8_t param = 0;  // (instn >> 4) & 0xff：espeak 给这条发声指令的相对音量
};

SoundRef FindSound(uint16_t program) {
    if (program == 0) return {};
    size_t i = program;
    const size_t nwords = g_phonindex.size() / 2;
    for (int guard = 0; guard < 4096; guard++) {
        if (i >= nwords) break;
        unsigned instn = U16(g_phonindex, i * 2);
        unsigned hi = instn >> 12;
        if (hi == 11 || hi == 12) {
            if (i + 1 >= nwords) break;
            unsigned p1 = U16(g_phonindex, (i + 1) * 2);
            return {((instn & 0xf) << 18) + (p1 << 2), hi == 12,
                    static_cast<uint8_t>((instn >> 4) & 0xff)};
        }
        if (instn == 0x0001) break;  // RETURN
        i += NumInstnWords(i);
    }
    return {};
}

void PrintFrames(const std::string& phname, size_t fmt_addr) {
    Seq s = ReadSeq(fmt_addr);
    std::printf("%s @ %zu  n_frames=%d%s\n", phname.c_str(), fmt_addr, s.n_frames,
                s.klatt ? " (klatt)" : "");
    std::printf("  idx flags len rms | f1 f2 f3 f4 f5 f6 f7 | h1 h2 h3 h4 h5 h6 h7 h8\n");
    for (size_t i = 0; i < s.frames.size(); i++) {
        const Frame& f = s.frames[i];
        std::printf("  %3zu  %04X %3u %3u |", i, f.frflags & 0xFFFF, f.length, f.rms);
        for (int k = 0; k < 7; k++) std::printf(" %4d", f.ffreq[k]);
        std::printf(" |");
        for (int k = 0; k < 8; k++) std::printf(" %3u", f.fheight[k]);
        std::printf("\n");
    }
}

void CsvEscape(std::string s) {
    for (char& c : s)
        if (c == ',') c = ';';
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf(
            "usage: espk_dump <data-dir> list\n"
            "       espk_dump <data-dir> phonemes <table>\n"
            "       espk_dump <data-dir> frames <table> <phoneme>\n"
            "       espk_dump <data-dir> csv <table> <out.csv>\n");
        return 1;
    }
    const std::string dir = argv[1];
    const std::string cmd = argv[2];
    if (!ReadAll(dir + "/phontab", &g_phontab) ||
        !ReadAll(dir + "/phonindex", &g_phonindex) ||
        !ReadAll(dir + "/phondata", &g_phondata)) {
        return 1;
    }
    std::printf("phontab %zu B / phonindex %zu B / phondata %zu B\n", g_phontab.size(),
                g_phonindex.size(), g_phondata.size());
    std::printf("phondata version %u, samplerate %u\n", U32(g_phondata, 0), U32(g_phondata, 4));

    std::vector<Table> tabs = ParseTables();
    int rec = static_cast<int>(kPhonemeTabSize);
    std::printf("tables %zu, PHONEME_TAB record size = %d\n\n", tabs.size(), rec);

    if (cmd == "list") {
        for (size_t i = 0; i < tabs.size(); i++)
            std::printf("%3zu  %-10s n=%d\n", i, tabs[i].name.c_str(), tabs[i].n);
        return 0;
    }

    auto find_table = [&](const std::string& name) -> int {
        for (size_t i = 0; i < tabs.size(); i++)
            if (tabs[i].name == name) return static_cast<int>(i);
        return -1;
    };

    if (argc < 4) return 1;
    int ti = find_table(argv[3]);
    if (ti < 0) {
        std::fprintf(stderr, "no such table: %s\n", argv[3]);
        return 1;
    }
    const Table& t = tabs[ti];

    if (cmd == "phonemes") {
        std::printf("%-6s %-4s %-10s %6s %6s %6s\n", "code", "name", "type", "program",
                    "length", "phflags");
        for (int i = 0; i < t.n; i++) {
            PhonemeTab ph = ReadPh(t, i);
            std::string nm = Mnemonic(ph.mnemonic);
            std::printf("%-6u %-4s %-10s %6u %6u %6u\n", ph.code, nm.c_str(), TypeName(ph.type),
                        ph.program, ph.std_length, ph.phflags);
        }
        return 0;
    }

    if (cmd == "frames") {
        if (argc < 5) return 1;
        const std::string want = argv[4];
        for (int i = 0; i < t.n; i++) {
            PhonemeTab ph = ReadPh(t, i);
            std::string nm = Mnemonic(ph.mnemonic);
            if (nm != want) continue;
            SoundRef sr = FindSound(ph.program);
            if (!sr.addr) {
                std::printf("%s: no sound address (program=%u) -> silence\n", nm.c_str(),
                            ph.program);
                return 0;
            }
            if (sr.wave) {
                // WAV 块：p[0..1]=字节数, p[2]=scale, p[3..]=数据（synthesize.c:236）
                // ★ scale != 0 表示 **8 位**采样，每字节一个样本、乘 scale；scale == 0 才是 16 位。
                const uint8_t scale = g_phondata[sr.addr + 2];
                const uint32_t bytes = g_phondata[sr.addr] | (g_phondata[sr.addr + 1] << 8);
                printf("%s: uses WAV sample @ %zu  (%u bytes, %s, param %u)", nm.c_str(), sr.addr,
                       bytes, scale == 0 ? "16-bit" : "8-bit", sr.param);
                if (sr.addr + 4 + bytes <= g_phondata.size() && bytes > 0) {
                    double peak = 0, sum2 = 0;
                    size_t n = 0;
                    const size_t base = sr.addr + 4;
                    if (scale == 0) {
                        for (uint32_t k = 0; k + 1 < bytes; k += 2) {
                            const int v = static_cast<int16_t>(g_phondata[base + k] |
                                                               (g_phondata[base + k + 1] << 8));
                            const double a = std::fabs(static_cast<double>(v)) / 32768.0;
                            if (a > peak) peak = a;
                            sum2 += a * a;
                            n++;
                        }
                    } else {
                        for (uint32_t k = 0; k < bytes; k++) {
                            const int v = static_cast<int8_t>(g_phondata[base + k]) * scale;
                            const double a = std::fabs(static_cast<double>(v)) / 32768.0;
                            if (a > peak) peak = a;
                            sum2 += a * a;
                            n++;
                        }
                    }
                    // espeak 播放时 wavegen.c:1007-1009 乘的系数：
                    //   value *= consonant_amp * general_amplitude; >>= 10; * amp/32
                    //   consonant_amp = 90*26/100 = 23（voices.c:282 与 wavegen.c:1123）
                    //   general_amplitude = 60（wavegen.c:58）
                    //   amp = param*32/100，param == 0 表示 100%（synthesize.c:363 DoSample3）
                    const double amp_pct = (sr.param == 0) ? 100.0 : sr.param;
                    const double chain = (23.0 * 60.0 / 1024.0) * (amp_pct / 100.0);
                    printf("  peak %.3f  rms %.4f  -> x%.3f = peak %.3f FS", peak,
                           n ? std::sqrt(sum2 / static_cast<double>(n)) : 0.0, chain,
                           peak * chain);
                }
                printf("\n");
                return 0;
            }
            PrintFrames(nm, sr.addr);
            return 0;
        }
        std::fprintf(stderr, "phoneme '%s' not found in table %s\n", want.c_str(), t.name.c_str());
        return 1;
    }

    if (cmd == "csv") {
        if (argc < 5) return 1;
        FILE* f = std::fopen(argv[4], "wb");
        if (!f) {
            std::fprintf(stderr, "cannot write %s\n", argv[4]);
            return 1;
        }
        std::fprintf(f, "table,code,phoneme,type,program,phflags,fmt_addr,frame,frflags,length,rms,"
                        "f1,f2,f3,f4,f5,f6,f7,h1,h2,h3,h4,h5,h6,h7,h8\n");
        int rows = 0, missing = 0, silent = 0;
        for (int i = 0; i < t.n; i++) {
            PhonemeTab ph = ReadPh(t, i);
            std::string nm = Mnemonic(ph.mnemonic);
            CsvEscape(nm);
            SoundRef sr = FindSound(ph.program);
            if (!sr.addr || sr.wave) {
                if (sr.wave)
                    missing++;
                else
                    silent++;
                std::fprintf(f, "%s,%u,%s,%s,%u,%u,%zu,-1,0,0,0,,,,,,,,,,,,\n", t.name.c_str(),
                             ph.code, nm.c_str(), TypeName(ph.type), ph.program, ph.phflags,
                             sr.addr);
                continue;
            }
            const size_t fmt = sr.addr;
            Seq s = ReadSeq(fmt);
            for (size_t k = 0; k < s.frames.size(); k++) {
                const Frame& fr = s.frames[k];
                std::fprintf(f, "%s,%u,%s,%s,%u,%u,%zu,%zu,%d,%u,%u", t.name.c_str(), ph.code,
                             nm.c_str(), TypeName(ph.type), ph.program, ph.phflags, fmt, k,
                             fr.frflags, fr.length, fr.rms);
                for (int z = 0; z < 7; z++) std::fprintf(f, ",%d", fr.ffreq[z]);
                for (int z = 0; z < 8; z++) std::fprintf(f, ",%u", fr.fheight[z]);
                std::fprintf(f, "\n");
                rows++;
            }
        }
        std::fclose(f);
        std::printf("wrote %s  (%d frame rows, %d phonemes without FMT)\n", argv[4], rows, missing);
        return 0;
    }

    std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
    return 1;
}