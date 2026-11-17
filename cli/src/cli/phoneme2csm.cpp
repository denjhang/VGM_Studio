// phoneme2csm —— espeak-ng 的音素串 + 共振峰帧 → YM2151 CSM VGM（中/英/日）。
//
// 数据来源（不复制 espeak-ng 的代码，只读它编译出来的数据文件与命令行输出）：
//   * 音素串：espeak-ng -q -x 的输出（--phonemes 直接收，--text 时调外部进程拿）
//   * 共振峰：espeak-ng-data/{phontab,phonindex,phondata}，见 espeak_data.h
//   * 声调  ：cmn 的 Tone(p1,p2,...) 编译进 PHONEME_TAB 的 start_type/end_type
//             （compiledata.c:1384-1390，取 min/max）
//
// 映射规则（由 docs/CX5M-CSM-ENGINE-CHOICE.md 的实测预算决定）：
//   * F1..F4 → ch0..ch3 的 KC；KC 只有半音网格，每个共振峰取最近的合法 KC
//   * 共振峰幅度 fheight(0..255) → TL（0.7526 dB/单位）
//   * F0 由音素内的音高轮廓决定；Timer A index = 1024 − clock/(64·F0)
//   * 清擦音 → ch7 噪声发生器（0x0F bit7 + 低 5 位周期），幅度用帧 rms → TL
//   * 一条 CSM 记录 = 一个 F0 周期，所以时间分辨率随 F0 变（芯片事实）
//
// 用法：
//   phoneme2csm --data refs/espeak-ng/build/espeak-ng-data --lang cmn \
//               --phonemes "ni35X'Au214" -o out/espeak/zh.vgm
//   phoneme2csm --data ... --lang en --text "hello world" -o out/espeak/en.vgm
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

#include "espeak_data.h"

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
        data_.push_back(0x66);
        std::vector<uint8_t> out(0x80, 0);
        std::memcpy(out.data(), "Vgm ", 4);
        PutLE32(&out, 0x04, static_cast<uint32_t>(0x80 - 4 + data_.size()));
        PutLE32(&out, 0x08, 0x150);
        PutLE32(&out, 0x18, samples_);
        PutLE32(&out, 0x24, 60);
        PutLE32(&out, 0x30, kChipClock);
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

uint16_t TimerAIndex(double f0) {
    if (f0 <= 0) f0 = 100.0;
    double idx = 1024.0 - static_cast<double>(kChipClock) / (64.0 * f0);
    int v = static_cast<int>(std::lround(idx));
    return static_cast<uint16_t>(std::clamp(v, 0, 1023));
}

// ── 音素串解析 ───────────────────────────────────────────────────────────
struct Token {
    int code = 0;
    std::string name;
    uint8_t type = 0;
    uint8_t start_type = 0;  // 声调起点（espeak 的 0..100 刻度）
    uint8_t end_type = 0;    // 声调终点
    bool has_tone = false;
    std::string tone_name;   // 声调标记本身（"1"/"2"/"3"/"4"/"5"/"214"…）
    bool stressed = false;
    int table = -1;          // 音素所在的表（可能来自 includes 链）
    int index_in_table = -1;
};

struct Seg {
    Token tok;
    double dur_ms = 0;
    double f0_start = 0;
    double f0_mid = 0;
    double f0_end = 0;
    bool has_mid = false;
    std::vector<espk::Frame> frames;
};

// 从音素串里切音素：用"本表 + includes 链"的已知名字做最长匹配，
// 未匹配的字符当标记丢掉（' 重音 / , 次重音 / _| 停顿 / 数字外的杂字符）。
std::vector<Token> ParsePhonemes(const std::string& s, const espk::Data& data, int table,
                                 int* unmatched) {
    std::vector<Token> out;
    auto all = data.AllPhonemes(table);
    std::vector<std::pair<std::string, std::pair<int, int>>> names;
    for (const auto& e : all) names.push_back(e);
    std::sort(names.begin(), names.end(),
              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });

    if (unmatched) *unmatched = 0;
    bool pending_stress = false;
    size_t i = 0;
    while (i < s.size()) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\'' || c == ',') {
            pending_stress = true;
            i++;
            continue;
        }
        bool hit = false;
        for (const auto& nm : names) {
            if (s.compare(i, nm.first.size(), nm.first) != 0) continue;
            espk::Phoneme p = data.Get(nm.second.first, nm.second.second);
            Token t;
            t.code = p.code;
            t.name = nm.first;
            t.type = p.type;
            t.start_type = p.start_type;
            t.end_type = p.end_type;
            t.table = nm.second.first;
            t.index_in_table = nm.second.second;
            t.stressed = pending_stress;
            // 声调音素：名字全数字且 type==stress 且 start_type 非 0
            // （cmn 的 Tone(p1,p2,env) 编译成 start_type/end_type）
            bool all_digit = !t.name.empty();
            for (char d : t.name)
                if (d < '0' || d > '9') all_digit = false;
            if (p.type == 1 && all_digit && p.start_type != 0) t.has_tone = true;
            if (p.type == 2) pending_stress = false;
            out.push_back(t);
            i += nm.first.size();
            hit = true;
            break;
        }
        if (!hit) {
            if (unmatched) (*unmatched)++;
            i++;
        }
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
    std::string data_dir = "refs/espeak-ng/build/espeak-ng-data";
    std::string lang = "cmn";
    std::string table;
    std::string phonemes;
    std::string text;
    std::string espeak = "refs/espeak-ng/build/src/espeak-ng.exe";
    std::string out;
    double f0_base = 120.0;
    double speed = 1.0;
    int formant_gain = 8;
    int noise_gain = 3;
    bool noise = true;
};

// ★ 交给 cmd.exe 的两个坑（都实测踩过）：
//   1) 路径要反斜杠：`"refs/espeak-ng/…/espeak-ng.exe"` 正斜杠加引号会被拆成 `refs` 一条命令。
//   2) 整条命令不能以引号开头。`cmd /c "prog" args > out` 会把首尾两个引号吃掉，
//      于是变成 `prog args > out`（prog 变成裸路径）或彻底错位。
//   可靠做法：把命令写进临时 .bat，再 `call` 它 —— bat 里引号怎么用都不受影响。
std::string WinPath(const std::string& p) {
    std::string s = p;
    for (char& c : s)
        if (c == '/') c = '\\';
    return s;
}

bool RunEspeak(const Options& o, std::string* phonemes) {
    const std::string tmp_in = "out/espeak/_tmp_in.txt";
    const std::string tmp_out = "out/espeak/_tmp_out.txt";
    const std::string tmp_bat = "out/espeak/_run_espeak.bat";
    FILE* f = std::fopen(tmp_in.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", tmp_in.c_str());
        return false;
    }
    std::fwrite(o.text.data(), 1, o.text.size(), f);
    std::fputc('\n', f);
    std::fclose(f);

    std::string data_parent = o.data_dir;
    size_t slash = data_parent.find_last_of("/\\");
    if (slash != std::string::npos)
        data_parent = data_parent.substr(0, slash);
    else
        data_parent = ".";

    const std::string inner = "\"" + WinPath(o.espeak) + "\" --path=\"" + WinPath(data_parent) +
                              "\" -v " + o.lang + " -q -x -f \"" + WinPath(tmp_in) + "\" > \"" +
                              WinPath(tmp_out) + "\"";
    FILE* b = std::fopen(tmp_bat.c_str(), "wb");
    if (!b) {
        std::fprintf(stderr, "error: cannot write %s\n", tmp_bat.c_str());
        return false;
    }
    std::fprintf(b, "@echo off\r\n%s\r\n", inner.c_str());
    std::fclose(b);

    const std::string cmd = "call \"" + WinPath(tmp_bat) + "\"";
    int rc = std::system(cmd.c_str());
    if (rc != 0) {
        std::fprintf(stderr, "error: espeak-ng failed (rc=%d)\n  %s\n", rc, inner.c_str());
        return false;
    }
    FILE* g = std::fopen(tmp_out.c_str(), "rb");
    if (!g) return false;
    phonemes->clear();
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), g)) > 0) phonemes->append(buf, n);
    std::fclose(g);
    while (!phonemes->empty() &&
           (phonemes->back() == '\n' || phonemes->back() == '\r' || phonemes->back() == ' '))
        phonemes->pop_back();
    return true;
}

void Usage() {
    std::printf(
        "usage: phoneme2csm --data <espeak-ng-data> --lang cmn|en|ja\n"
        "                   (--text \"你好\" | --phonemes \"ni35X'Au214\")\n"
        "                   [--f0 120] [--speed 1.0] [--formant-gain 24]\n"
        "                   [--noise-gain 6] [--no-noise] [--espeak path] [-o out.vgm]\n");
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
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", path.c_str());
        return false;
    }
    size_t n = std::fwrite(b.data(), 1, b.size(), f);
    std::fclose(f);
    return n == b.size();
}

void WritePatch(VgmWriter* vgm) {
    for (int ch = 0; ch < 8; ch++) vgm->Reg(static_cast<uint8_t>(0x20 + ch), 0xC7);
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

void WriteTeardown(VgmWriter* vgm) {
    vgm->Reg(0x14, 0x33);
    vgm->Reg(0x0F, 0x00);
    for (int op = 0; op < 32; op++) vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);
    vgm->Wait(2048);
}

// 声调刻度 0..100 → 半音（50 单位 ≈ 1 个八度 ⇒ 0.24 半音/单位）
double ToneToSemi(int v) { return (v - 50) * 0.24; }

// ── 普通话音高轮廓 ───────────────────────────────────────────────────────
// ★ 不能用编译后的 start_type/end_type：`CompileToneSpec`（compiledata.c:1384）
//   存的是 **min/max**，把升降方向丢了，方向靠 envelope/p_fall 这类包络数据决定。
//   我们只读 phontab/phondata，不解析 envelope 数据文件，所以直接解析 **声调名**
//   —— 它就是 espeak-ng `-x` 输出的赵元任五度标记（1..5，1 最低 5 最高）。
//   五度 → 半音：(d − 3) × 2.5，即 1→−5、3→0、5→+5（整句跨度约 10 半音）。
//   espeak-ng 用到的名字：11 / 21 / 214 / 22 / 33 / 35 / 44 / 51 / 53 / 55 / 1 / 2 / 3 / 4 / 5。
//   两字符 = 起/终；三字符 = 起/中/终（三声 214 需要"降再升"的折线）。
struct ToneShape {
    double a = 0;  // 起点（半音）
    double b = 0;  // 中点（仅 has_mid 时有效）
    double c = 0;  // 终点
    bool has_mid = false;
};

double ChaoDigit(char d) { return (static_cast<double>(d - '0') - 3.0) * 2.5; }

ToneShape CmnTone(const std::string& name) {
    std::string digits;
    for (char c : name)
        if (c >= '1' && c <= '5') digits.push_back(c);
    if (digits.size() >= 3) return {ChaoDigit(digits[0]), ChaoDigit(digits[1]), ChaoDigit(digits[2]), true};
    if (digits.size() == 2) return {ChaoDigit(digits[0]), 0.0, ChaoDigit(digits[1]), false};
    if (digits.size() == 1) return {ChaoDigit(digits[0]), 0.0, ChaoDigit(digits[0]), false};
    return {0.0, 0.0, 0.0, false};
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = Utf8Args(argc, argv);
    const int nargs = static_cast<int>(args.size());
    Options o;
    for (int i = 1; i < nargs; i++) {
        std::string a = args[i];
        auto next = [&](const char* def) -> std::string {
            if (i + 1 < nargs) return args[++i];
            return def;
        };
        if (a == "--data") o.data_dir = next("");
        else if (a == "--lang") o.lang = next("cmn");
        else if (a == "--table") o.table = next("");
        else if (a == "--phonemes") o.phonemes = next("");
        else if (a == "--text") o.text = next("");
        else if (a == "--espeak") o.espeak = next("");
        else if (a == "-o" || a == "--out") o.out = next("");
        else if (a == "--f0") o.f0_base = std::atof(next("120").c_str());
        else if (a == "--speed") o.speed = std::atof(next("1").c_str());
        else if (a == "--formant-gain") o.formant_gain = std::atoi(next("8").c_str());
        else if (a == "--noise-gain") o.noise_gain = std::atoi(next("3").c_str());
        else if (a == "--no-noise") o.noise = false;
        else if (a == "-h" || a == "--help") {
            Usage();
            return 0;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
            Usage();
            return 1;
        }
    }
    if (o.phonemes.empty() && o.text.empty()) {
        Usage();
        return 1;
    }

    espk::Data data;
    if (!data.Load(o.data_dir)) {
        std::fprintf(stderr, "error: cannot load espeak-ng data from %s\n", o.data_dir.c_str());
        return 1;
    }
    const std::string table_name = o.table.empty() ? o.lang : o.table;
    const int table = data.table_index(table_name);
    if (table < 0) {
        std::fprintf(stderr, "error: no phoneme table named '%s'\n", table_name.c_str());
        return 1;
    }

    std::string phoneme_str = o.phonemes;
    if (phoneme_str.empty()) {
        if (!RunEspeak(o, &phoneme_str)) return 1;
        std::printf("phonemes = %s\n", phoneme_str.c_str());
    }

    int unmatched = 0;
    std::vector<Token> toks = ParsePhonemes(phoneme_str, data, table, &unmatched);
    if (toks.empty()) {
        std::fprintf(stderr, "error: no phonemes parsed from '%s'\n", phoneme_str.c_str());
        return 1;
    }
    AssignTones(&toks);

    const bool tone_lang = (table_name == "cmn" || table_name == "yue" || table_name == "vi");
    std::printf("table=%s  phonemes=%zu  unmatched=%d  tone_language=%s\n", table_name.c_str(),
                toks.size(), unmatched, tone_lang ? "yes" : "no");

    // ── 每个发声音素：帧 + 时长 + 音高轮廓 ────────────────────────────────
    std::vector<Seg> segs;
    double t_cursor = 0;
    for (size_t i = 0; i < toks.size(); i++) {
        const Token& t = toks[i];
        // 纯声调标记（已被前面的元音吸收）不单独成段
        if (t.has_tone && t.type == 1) continue;
        if (t.type == 0) continue;  // pause

        Seg s;
        s.tok = t;
        const size_t fmt = data.FmtAddr(t.table, t.index_in_table);
        if (fmt) {
            espk::Seq seq = data.ReadSeq(fmt);
            s.frames = seq.frames;
        }
        s.dur_ms = PhonemeDurationMs(t, s.frames) / std::max(0.2, o.speed);

        if (tone_lang && t.has_tone) {
            const ToneShape sh = CmnTone(t.tone_name);
            s.f0_start = o.f0_base * std::pow(2.0, sh.a / 12.0);
            s.f0_mid = o.f0_base * std::pow(2.0, sh.b / 12.0);
            s.f0_end = o.f0_base * std::pow(2.0, sh.c / 12.0);
            s.has_mid = sh.has_mid;
        } else if (t.type == 2) {
            double decl = -1.0 * (t_cursor / 1000.0);
            double stress = t.stressed ? 2.5 : 0.0;
            s.f0_start = o.f0_base * std::pow(2.0, (decl + stress) / 12.0);
            s.f0_end = o.f0_base * std::pow(2.0, decl / 12.0);
        } else {
            double f = segs.empty() ? o.f0_base : segs.back().f0_end;
            s.f0_start = s.f0_end = f;
        }
        t_cursor += s.dur_ms;
        segs.push_back(s);
    }

    if (segs.empty()) {
        std::fprintf(stderr, "error: nothing to synthesize\n");
        return 1;
    }

    // 句尾降调：最后一个元音再降 3 半音
    for (size_t i = segs.size(); i-- > 0;) {
        if (segs[i].tok.type == 2 && !segs[i].tok.has_tone) {
            segs[i].f0_end *= std::pow(2.0, -3.0 / 12.0);
            break;
        }
    }

    // ── 写出 VGM + CSV ───────────────────────────────────────────────────
    VgmWriter vgm;
    WritePatch(&vgm);

    std::string csv;
    csv.reserve(1 << 16);
    csv += "record,phoneme,char,block,attr,frame,tl0,tl1,tl2,tl3,kc0,kc1,kc2,kc3,"
           "timerA_index,f0_hz,f1_hz,f2_hz,f3_hz,f4_hz,start_sample,period_samples,end_flag\n";

    unsigned record_no = 0;
    unsigned phoneme_id = 0;
    for (const Seg& s : segs) {
        const Token& t = s.tok;
        // ★ espeak-ng 的擦音与塞音用 **录好的 WAV 采样**（不是共振峰帧），本工具
        //   拿不到那些波形，就一律改用 ch7 噪声发生器近似：有 FMT 帧的段走 4 路
        //   共振峰，没 FMT 帧的非元音段走噪声。两类在 CSV 的 attr 列分开标（1=含噪声），
        //   wavcheck 对噪声段不判 Timer A 周期性。
        const bool wav_only = s.frames.empty() && !espk::IsVowel(t.type);
        const bool fric = espk::IsFricative(t.type) || wav_only;
        const bool voiced = espk::IsVowel(t.type) || t.type == 8 || t.type == 3 || t.type == 7;

        const double f0_avg = 0.5 * (s.f0_start + s.f0_end);
        uint32_t n_rec = static_cast<uint32_t>(
            std::max(1.0, std::round(s.dur_ms / 1000.0 * f0_avg)));

        std::printf("  seg %-4s type=%-9s %5.0f ms  %3u rec  F0 %.0f→%.0f Hz  frames=%zu\n",
                    t.name.c_str(), espk::TypeName(t.type), s.dur_ms, n_rec, s.f0_start,
                    s.f0_end, s.frames.size());

        const int noise_period = NoisePeriodFor(t.name);
        if (o.noise && fric) {
            vgm.Reg(0x0F, static_cast<uint8_t>(0x80 | (noise_period & 0x1F)));
        } else if (o.noise) {
            vgm.Reg(0x0F, 0x00);
            vgm.Reg(0x7F, 0x7F);
        }

        for (uint32_t k = 0; k < n_rec; k++) {
            const double u = (n_rec > 1) ? static_cast<double>(k) / (n_rec - 1) : 0.0;
            // 三段折线：三声（214）需要"先降后升"，其余声调中点是直线内插
            double f0;
            if (s.has_mid) {
                f0 = (u < 0.5) ? s.f0_start + (s.f0_mid - s.f0_start) * (u * 2.0)
                               : s.f0_mid + (s.f0_end - s.f0_mid) * ((u - 0.5) * 2.0);
            } else {
                f0 = s.f0_start + (s.f0_end - s.f0_start) * u;
            }
            const uint16_t idx = TimerAIndex(f0);

            int tl[4] = {127, 127, 127, 127};
            uint8_t kc[4] = {0x40, 0x40, 0x40, 0x40};
            int frame_ix = 0;
            if (!s.frames.empty()) {
                int total = 0;
                for (const auto& f : s.frames) total += f.length;
                int target = static_cast<int>(u * std::max(1, total));
                int acc = 0;
                for (size_t fi = 0; fi < s.frames.size(); fi++) {
                    acc += s.frames[fi].length;
                    frame_ix = static_cast<int>(fi);
                    if (acc >= target) break;
                }
                const espk::Frame& f = s.frames[static_cast<size_t>(frame_ix)];
                for (int z = 0; z < 4; z++) {
                    double hz = f.ffreq[z];
                    // ★ CSM 的谱只有 F0 的谐波，没有任何能量落在 F0 以下。
                    //   espeak 的某些辅音（如 en 的 /t/）F1 只有 116 Hz，比 F0 还低，
                    //   直接映射过去就是"共振峰在基频之下"，整段几乎无声。
                    //   所以把低于 1.25·F0 的共振峰抬到 1.25·F0（合成器常规做法）。
                    if (hz > 0 && hz < 1.25 * f0) hz = 1.25 * f0;
                    if (hz < 60.0) {
                        tl[z] = 127;
                        continue;
                    }
                    kc[z] = HzToKc(hz);
                    tl[z] = HeightToTl(f.fheight[z], o.formant_gain);
                }
            }

            if (o.noise && fric) {
                int h = 60;
                if (!s.frames.empty())
                    h = s.frames[static_cast<size_t>(frame_ix)].rms;
                else if (!voiced)
                    h = 70;
                vgm.Reg(0x7F, HeightToTl(h, o.noise_gain));
            }

            vgm.Reg(0x10, static_cast<uint8_t>((idx >> 2) & 0xFF));
            vgm.Reg(0x11, static_cast<uint8_t>((idx & 3) | (k + 1 == n_rec ? 0x80 : 0)));
            for (int z = 0; z < 4; z++) vgm.Reg(static_cast<uint8_t>(0x28 + z), kc[z]);
            for (int z = 0; z < 4; z++)
                vgm.Reg(static_cast<uint8_t>(0x60 + z), static_cast<uint8_t>(tl[z]));
            vgm.Reg(0x14, 0x9F);

            const uint32_t per = PeriodSamples(f0);
            char buf[320];
            std::snprintf(buf, sizeof(buf),
                          "%u,%u,%02X,%04X,%02X,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.1f,"
                          "%.1f,%.1f,%.1f,%.1f,%u,%u,%d,%u",
                          record_no, phoneme_id, t.code, 0u, 0u, frame_ix, tl[0], tl[1], tl[2],
                          tl[3], kc[0], kc[1], kc[2], kc[3], idx, f0, KcToHz(kc[0]),
                          KcToHz(kc[1]), KcToHz(kc[2]), KcToHz(kc[3]), vgm.samples(), per,
                          (k + 1 == n_rec) ? 1 : 0, fric ? (noise_period + 1) : 0);
            csv += buf;
            csv += "\n";
            vgm.Wait(per);
            record_no++;
        }
        phoneme_id++;
    }

    WriteTeardown(&vgm);

    const std::string out = o.out.empty() ? "out/espeak/speech.vgm" : o.out;
    std::vector<uint8_t> bytes = vgm.Finish();
    if (!WriteFile(out, bytes)) return 1;

    std::string csv_path = out;
    size_t dot = csv_path.find_last_of('.');
    if (dot != std::string::npos) csv_path = csv_path.substr(0, dot);
    csv_path += ".csv";
    FILE* f = std::fopen(csv_path.c_str(), "wb");
    if (f) {
        std::fwrite(csv.data(), 1, csv.size(), f);
        std::fclose(f);
    }

    std::printf("vgm = %s  (%zu bytes, %u samples, %.2f s)\n", out.c_str(), bytes.size(),
                vgm.samples(), vgm.samples() / static_cast<double>(kSampleRate));
    std::printf("csv = %s  (%u records)\n", csv_path.c_str(), record_no);
    return 0;
}