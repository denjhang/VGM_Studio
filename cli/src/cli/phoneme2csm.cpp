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
    uint8_t std_length = 0;  // PHONEME_TAB.std_length：停顿是 mS/2，元音也是
    int pause_ms = 0;        // >0 = 这是合成出来的"静音段"（标点引出的从句停顿）
    bool has_tone = false;
    std::string tone_name;   // 声调标记本身（"1"/"2"/"3"/"4"/"214"…）
    bool stressed = false;
    bool newword = false;    // 该音素是词（中文里是"字"）的首音素
    bool tone_table = false; // 所在表是声调语言（cmn/yue/vi）
    int table = -1;          // 音素所在的表（可能来自 includes 链）
    int index_in_table = -1;
};

struct Seg {
    Token tok;
    double dur_ms = 0;
    double gap_ms = 0;       // 本段开始前的 prepause（静音），来自 espeak 的 prepause 表
    double f0_start = 0;
    double f0_mid = 0;
    double f0_end = 0;
    bool has_mid = false;
    std::vector<espk::Frame> frames;
    bool wav_only = false;   // espeak 里这条音素只有 WAV、没有共振峰帧
    double wav_dbfs = -60.0; // 该 WAV 按 espeak 的增益链换算出的峰值 dBFS（有 WAV 时有效）
    bool is_pause = false;    // 纯静音段（词边界、标点从句停顿）
    // 这条 WAV 的谱形状（e10/e50/e90 + 平坦度）。只在 wav_only 时有意义：
    // 无噪声方案要按它的 e10/e90 给 4 路自反馈通道布点。
    espk::WaveBand band;
};

// 从音素串里切音素：用"当前表 + includes 链"的已知名字做最长匹配。
// ★ 支持 **多语言混写**：espeak-ng 的 -x 输出在切换语言时插入 `(en)` / `(cmn)` /
//   `(ja)` 这样的表名标记（translate.c 的 SWITCH 音素打印成 `(表名)`）。原来只按
//   单一表解析，混写时会把 `(en)` 里的 e / n 当成音素、h@l'oU 一个也认不出。
//   现在遇到 `(名字)` 就切换活动表。
// ★ 空格是词边界：en 的 -x 输出用空格分词但**不加** `_|`，中文/日文加 `_|`。
//   两者都插一个"边界"伪音素（code = phonPAUSE_VSHORT = 23），下游统一处理。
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

    auto push_boundary = [&]() {
        Token b;
        b.code = 23;  // phonPAUSE_VSHORT：词边界，本身不发声
        b.name = "_|";
        b.type = 0;
        b.table = -1;
        b.index_in_table = -1;
        out.push_back(b);
    };

    if (unmatched) *unmatched = 0;
    bool pending_stress = false;
    bool pending_boundary = false;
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
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            pending_boundary = true;
            i++;
            continue;
        }
        if (c == '\'' || c == ',') {
            pending_stress = true;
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
            if (pending_boundary) {
                push_boundary();
                pending_boundary = false;
            }
            espk::Phoneme p = data.Get(nm.second.first, nm.second.second);
            Token t;
            t.code = p.code;
            t.name = nm.first;
            t.type = p.type;
            t.start_type = p.start_type;
            t.end_type = p.end_type;
            t.std_length = p.std_length;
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
            // ★ 混写时 espeak 会给外文词的元音也挂上中文声调数字（cmn 声库读英文
            //   就是 `h@55l'oU55`）。这类元音本身来自 en 表，不该套中文调型，
            //   否则英文单词会读成"一声"。所以按音素**自己所属的表**判断。
            const std::string& tn = data.table_names()[static_cast<size_t>(nm.second.first)];
            t.tone_table = (tn == "cmn" || tn == "yue" || tn == "vi");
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
    std::string txt;      // 输入文本文件（可中英日混写）
    bool noise = true;
    // 辅音激励方式：
    //   true  = ch7 的 LFSR 噪声发生器（YM2151 独有，最像 /s/）
    //   false = ch4..ch7 四路 **算子自反馈混沌**（不依赖噪声通道，OPL/OPN 的 CSM 也能用）
    bool cons_fb = false;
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

bool RunEspeakText(const Options& o, const std::string& voice, const std::string& text,
                   std::string* phonemes) {
    const std::string tmp_in = "out/espeak/_tmp_in.txt";
    const std::string tmp_out = "out/espeak/_tmp_out.txt";
    const std::string tmp_bat = "out/espeak/_run_espeak.bat";
    FILE* f = std::fopen(tmp_in.c_str(), "wb");
    if (!f) {
        std::fprintf(stderr, "error: cannot write %s\n", tmp_in.c_str());
        return false;
    }
    std::fwrite(text.data(), 1, text.size(), f);
    std::fputc('\n', f);
    std::fclose(f);

    std::string data_parent = o.data_dir;
    size_t slash = data_parent.find_last_of("/\\");
    if (slash != std::string::npos)
        data_parent = data_parent.substr(0, slash);
    else
        data_parent = ".";

    const std::string inner = "\"" + WinPath(o.espeak) + "\" --path=\"" + WinPath(data_parent) +
                              "\" -v " + voice + " -q -x" + (o.speed != 1.0 ? "" : "") +
                              " -f \"" + WinPath(tmp_in) + "\" > \"" + WinPath(tmp_out) + "\"";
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

bool RunEspeak(const Options& o, std::string* phonemes) {
    return RunEspeakText(o, o.lang, o.text, phonemes);
}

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
// 假名段用 ja；纯汉字段用 cmn。--lang ja 时反过来：汉字按日文读，拉丁仍走 ja 的子过程。
std::vector<TextRun> SplitRuns(const std::string& text, const std::string& main_lang) {
    std::vector<TextRun> runs;
    std::string cur;
    Script cur_script = Script::LATIN;
    bool have_cur = false;
    std::string pending;  // 尚未归属的空白/标点

    auto voice_for = [&](Script sc) -> std::string {
        if (sc == Script::KANA) return "ja";
        if (sc == Script::CJK) return main_lang == "ja" ? "ja" : "cmn";
        return main_lang;  // 拉丁：交给主声库（cmn 内部会切 en）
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

std::string BuildMixedPhonemes(const Options& o, std::vector<TextRun>* runs_out) {
    const std::vector<TextRun> runs = SplitRuns(o.text, o.lang);
    if (runs_out) *runs_out = runs;
    std::string out;
    for (const TextRun& r : runs) {
        std::string ph;
        if (!RunEspeakText(o, r.voice, r.text, &ph)) return std::string();
        if (!out.empty()) out += " _| ";
        out += "(" + r.voice + ")" + ph;
    }
    return out;
}

bool ReadTextFile(const std::string& path, std::string* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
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
        "usage: phoneme2csm --data <espeak-ng-data> --lang cmn|en|ja\n"
        "                   (--text \"你好\" | --phonemes \"ni35X'Au214\")\n"
        "                   [--f0 120] [--speed 1.0] [--formant-gain 24]\n"
        "                   [--cons noise|fb|off] [--espeak path] [-o out.vgm]\n"
        "\n"
        "  --cons noise  擦音/塞音用 ch7 噪声发生器（默认，YM2151 独有）\n"
        "  --cons fb     擦音/塞音用 ch4..ch7 的四路 **算子自反馈混沌**（不依赖噪声通道，\n"
        "                OPL/OPN 一类没有噪声的 CSM 也能用）\n"
        "  --cons off    辅音完全不出声（只为对照）\n");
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

void WritePatch(VgmWriter* vgm, bool cons_fb) {
    // ch0..ch3 是共振峰通道：ALG=7 四算子全并联、无反馈。
    // ch4..ch7 在无噪声模式下是"辅音通道"：ALG=4 (M1->C1)+(M2->C2)、M1 FB=7。
    for (int ch = 0; ch < 8; ch++) {
        const bool cons = cons_fb && ch >= 4;
        // 0xC7 = 左右开 + FB=0 + ALG=7（四算子并联）
        // 0xC0|FB7|ALG4 = 左右开 + 自反馈 + (M1->C1)+(M2->C2)
        vgm->Reg(static_cast<uint8_t>(0x20 + ch),
                 cons ? static_cast<uint8_t>(0xC0 | (7 << 3) | 4) : static_cast<uint8_t>(0xC7));
    }
    for (int op = 0; op < 32; op++) {
        vgm->Reg(static_cast<uint8_t>(0x40 + op), 0x01);  // DT1=0 MUL=1
        vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);  // TL 静音
        vgm->Reg(static_cast<uint8_t>(0x80 + op), 0x1F);  // AR=31
        vgm->Reg(static_cast<uint8_t>(0xA0 + op), 0x00);
        vgm->Reg(static_cast<uint8_t>(0xC0 + op), 0x00);
        vgm->Reg(static_cast<uint8_t>(0xE0 + op), 0x00);  // D1L=0 RR=0
    }
    if (cons_fb) {
        // 辅音通道的 C1（OP2）载波用不同 MUL，避免四路混沌完全同步
        for (int k = 0; k < 4; k++)
            vgm->Reg(static_cast<uint8_t>(0x50 + 4 + k), static_cast<uint8_t>(k + 1));
    }
    for (int ch = 0; ch < 8; ch++) vgm->Reg(static_cast<uint8_t>(0x08 + ch), 0x00);
    vgm->Reg(0x18, 0x00);
    vgm->Reg(0x19, 0x00);
    vgm->Reg(0x1A, 0x80);
    vgm->Reg(0x1B, 0x00);
    vgm->Reg(0x0F, 0x00);
    vgm->Reg(0x14, 0x9F);
}

// 无噪声模式下 ch4..ch7 是常开的自反馈混沌源：只要 C1 的 TL 不是 127，
// 它就会一直响。所以每个静音块都必须显式把它们关掉，否则停顿里会留着
// 上一段擦音的尾巴（实测：不加这句，标点停顿测得 −31 dBFS 而不是静音）。
void MuteFeedback(VgmWriter* vgm) {
    for (int ch = 4; ch < 8; ch++) {
        vgm->Reg(static_cast<uint8_t>(0x60 + ch), 0x7F);        // M1
        vgm->Reg(static_cast<uint8_t>(0x60 + 2 * 8 + ch), 0x7F);  // C1
    }
}

void WriteTeardown(VgmWriter* vgm) {
    vgm->Reg(0x14, 0x33);
    vgm->Reg(0x0F, 0x00);
    for (int op = 0; op < 32; op++) vgm->Reg(static_cast<uint8_t>(0x60 + op), 0x7F);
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
struct FrameSample {
    double ffreq[7] = {0, 0, 0, 0, 0, 0, 0};
    double fheight[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    double rms = 0.0;
    bool ok = false;
};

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

// ── 每个字的音量包络 ─────────────────────────────────────────────────────
// 帧里的 rms 是 **总能量**（spect.c:217 GetFrameRms：把 9 个峰合成谐波谱后求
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

// ── 无噪声辅音：四路算子自反馈混沌 ──────────────────────────────────────
// 为什么可以不用 ch7 噪声（这是用户提的关键问题：OPL/OPN 的 CSM 完全没有噪声通道）：
//   * ym2151.c:1054  `op->fb_shift = ((v>>3)&7) ? ((v>>3)&7)+6 : 0` —— FB 只作用于 M1；
//   * FB=7 时 M1 的输出回授进自己的相位调制，状态进混沌，输出**非周期**
//     （实测自相关峰 0.06，谱平坦度 0.5）—— 这本身就是宽带源；
//   * 上一条只有在 ALG 允许 M1 自反馈成立时才有意义：ALG=4 = (M1->C1)+(M2->C2)，
//     M1 当调制器、C1 当载波 ⇒ 输出是**以 C1 的 KC 为中心的带通噪声**。
//   * 实测（out/tmpbuild/cons_4ch.exe）：M1 的 TL 是"音色旋钮"（越大越暗），
//     C1 的 TL 是"响度旋钮"（0.75 dB/单位），KC 决定每个通道的谱中心。
//     KC 上限 4.19 kHz（oct7 B），所以 /s/ 的 4…6 kHz 主体只能靠混沌 + 高 KC 逼近，
//     纯正弦做不到 —— 这就是"为什么必须有自反馈"的量化理由。
//   * C1 的 TL（0x70..0x73）**不是** CSM 自动写的寄存器，但 VGM 播放器可以逐记录写，
//     所以响度包络照样能逐记录做（ROM 只写 4 个寄存器是它的记录格式限制，不是芯片限制）。
//
// 布点：espeak 那条擦音的 WAV 谱（espk::WaveBand 的 e10/e50/e90）→ 4 路中心频率。
//   四路取 e10..e90 之间的对数等分点，第 k 路的目标频率 = e10 * (e90/e10)^(k/3)。
//   实测这样的四路合并后 e10/e50/e90 与 espeak 的目标误差 < 3 个 1/3 倍频程。
struct FbPlan {
    bool ok = false;
    int kc[4] = {0, 0, 0, 0};
    int m1_tl = 34;   // 音色：混沌带宽（实测 34 最接近 espeak 的擦音谱）
    int c1_tl = 44;   // 响度基准（再叠 rms 包络与 WAV 电平）
    int mul[4] = {1, 2, 3, 4};
};

FbPlan FbPlanFor(const espk::WaveBand& b) {
    FbPlan p;
    if (!b.ok || b.e10 <= 0 || b.e90 <= b.e10) return p;
    double lo = std::max(120.0, b.e10);
    double hi = std::min(9000.0, b.e90);
    // 极窄的谱（如 espeak 的 /h/，e10=e90=108）会把 hi 压到 lo 以下，
    // 四路就挤在同一个半音里，反而做不出宽带。给它一个最小跨度（1 个八度）。
    if (hi < lo * 2.0) hi = lo * 2.0;
    for (int k = 0; k < 4; k++) {
        const double u = (k + 0.5) / 4.0;  // 0.125 / 0.375 / 0.625 / 0.875
        p.kc[k] = HzToKc(lo * std::pow(hi / lo, u));
    }
    p.ok = true;
    return p;
}

// espeak 擦音的谱越平（白噪声），M1 的 TL 越小（调制指数越大、越亮）；
// 越窄（如 /h/ 的低频脉冲串），TL 越大（几乎只剩载波）。
FbPlan FbPlanFor(const espk::WaveBand& b, double wav_dbfs, double target_dbfs) {
    FbPlan p = FbPlanFor(b);
    if (!p.ok) return p;
    // ★ M1 的 TL 固定 34，不要按 flat 去调。实测这个值是"音色旋钮"：
    //   TL 越大调制指数越小、谱越窄、**载波越响**（TL 34→44 响度不变，
    //   但 TL 39 那次整段冲到 −18 dBFS，比元音还响）。响度必须只由 C1 控制，
    //   否则擦音又会盖住共振峰 —— 这就是噪声版踩过的同一个坑。
    p.m1_tl = 34;
    // C1 的 TL 反推：实测四路 C1 TL=44 时整段 RMS = −37.8 dBFS
    // （out/tmpbuild/four_s_t34_c44.wav），TL 每单位 0.7526 dB。
    // 44 是"基准 TL"；在这个 TL 下实测的段内 RMS 是 −39.6 dBFS
    // （探针 four_s_t34_c44 量到 −37.8，但进到真实语句里因为帧包络插值
    //  与段长更短，实测 −39.6，以语句内实测为准）。
    constexpr double kRefAt44 = -39.6;
    double want = target_dbfs;
    if (want < -70.0) want = -46.0;
    // ★ 符号：TL 越大越轻。想要的电平比参考**低** n dB（want − ref < 0）时，
    //   TL 要**变大**，所以是 `44 − (want−ref)/0.7526`。写成加号会把最轻的
    //   擦音（/f/、/θ/，WAV rms −45）算成 TL 20 = 比参考还响 18 dB。
    p.c1_tl = static_cast<int>(std::lround(44.0 - (want - kRefAt44) / 0.7526));
    p.c1_tl = std::clamp(p.c1_tl, 0, 120);
    (void)wav_dbfs;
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
        else if (a == "--txt" || a == "-f") o.txt = next("");
        else if (a == "--no-noise") o.noise = false;
        else if (a == "--cons" || a == "--consonant") {
            const std::string v = next("fb");
            // noise（默认）= ch7 的 LFSR 噪声；fb = 四路算子自反馈混沌（不依赖噪声通道）
            if (v == "noise") { o.noise = true; o.cons_fb = false; }
            else if (v == "fb" || v == "chaos") { o.noise = false; o.cons_fb = true; }
            else if (v == "off" || v == "none") { o.noise = false; o.cons_fb = false; }
            else {
                std::fprintf(stderr, "error: --cons wants noise|fb|off, got '%s'\n", v.c_str());
                return 1;
            }
        }
        else if (a == "-h" || a == "--help") {
            Usage();
            return 0;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
            Usage();
            return 1;
        }
    }
    if (o.phonemes.empty() && o.text.empty() && o.txt.empty()) {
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

    // 输入三种来源：--phonemes（直接给音素串）> --text（命令行文本）> --txt（文件）
    // --txt 走"按书写系统切段 + 每段用自己的声库"，中/英/日可以混写在一个文件里。
    if (!o.txt.empty()) {
        std::string file_text;
        if (!ReadTextFile(o.txt, &file_text)) {
            std::fprintf(stderr, "error: cannot read %s\n", o.txt.c_str());
            return 1;
        }
        o.text = file_text;
        // 把换行转成分句（espeak 的换行 = 从句边界），其余原样
        std::vector<TextRun> runs;
        const std::string ph = BuildMixedPhonemes(o, &runs);
        if (ph.empty()) {
            std::fprintf(stderr, "error: espeak-ng produced no phonemes for %s\n", o.txt.c_str());
            return 1;
        }
        for (const TextRun& r : runs)
            std::printf("  run [%-4s] %s\n", r.voice.c_str(), r.text.c_str());
        std::printf("phonemes = %s\n", ph.c_str());
        o.phonemes = ph;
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

    // ── 每个音素：帧 + 时长 + 音高轮廓 + 前后停顿 ──────────────────────────
    // ★ 原来这里 `if (t.type == 0) continue;` 把所有停顿音素全丢掉，于是
    //   "你好世界" 四个字连成一条不断的音带 —— 用户说的"字与字之间根本没有停顿"。
    //   现在保留两类静音：
    //     1) 词边界（`_|` = phonPAUSE_VSHORT，code 23）：espeak 自己也不发声，
    //        它的作用就是让词之间不连读；这里按 0 ms 的段记录，实际间隔由下面
    //        的 prepause 表给出（擦音/塞音起头才有 15…60 ms，元音起头几乎为 0）。
    //     2) 标点/句末（`_:` `_` `_::` `_;_`）：std_length 就是 mS/2（phoneme.h:241），
    //        乘 2 得 mS；再由 ClausePauseMs 补上从句停顿。
    const double pause_factor = 0.77;  // 175 wpm 时 pause_factor/256 ≈ 196/256（setlengths.c:271）
    std::vector<Seg> segs;
    double t_cursor = 0;
    uint8_t prev_type = 0;
    bool word_initial = true;  // 下一个发声音素是不是词首
    const std::vector<double> clause_pauses = ClausePauses(o.text);
    size_t clause_ix = 0;
    double clause_t0 = 0;  // 当前从句的起点（用于把降调按从句重置）
    for (size_t i = 0; i < toks.size(); i++) {
        const Token& t = toks[i];
        // 纯声调标记（已被前面的元音吸收）不单独成段
        if (t.has_tone && t.type == 1) continue;

        if (t.type == 0) {
            // 词边界：不产生声音，但把"下一个音素是词首"记下来
            if (t.code == 23 || t.code == 10 || t.code == 11) {
                word_initial = true;
                continue;
            }
            // 真停顿：std_length 是 mS/2（phoneme.h:241）。std_length == 0 的停顿
            // （`_|` code 23、base1 里那个叫 `1` 的 pause、`||` 等）在 espeak 里
            // **不产生时长**，只起"断开链接"的作用 —— 不能给它兜底几百 ms，
            // 否则每个词边界都会插入静音（混写英文时尤其明显）。
            double ms = t.std_length * 2.0;
            if (ms <= 0) {
                // code 9 = phonPAUSE：句末。espeak 这里的长度根本不是 std_length，
                // 而是标点的 CLAUSE_PAUSE（translate.c:1157/1883）。原文里的标点
                // 在 phoneme 串里已经丢了，所以按出现顺序从原文补。
                if (t.code != 9) {
                    word_initial = true;
                    continue;
                }
                ms = clause_pauses.empty() ? 10.0 : clause_pauses[clause_ix];
                if (clause_ix + 1 < clause_pauses.size()) clause_ix++;
            }
            ms *= pause_factor;
            Seg p;
            p.tok = t;
            p.is_pause = true;
            p.dur_ms = ms;
            double f = segs.empty() ? o.f0_base : segs.back().f0_end;
            p.f0_start = p.f0_end = f;
            segs.push_back(p);
            std::printf("  gap  (pause %-4s code %2d) %5.0f ms\n", t.name.c_str(), t.code, ms);
            t_cursor += ms;
            clause_t0 = t_cursor;  // 从句边界：降调重新起算
            prev_type = 0;
            word_initial = true;
            continue;
        }

        Seg s;
        s.tok = t;
        // ★ 清擦音（phFRICATIVE = 6）与塞音（phSTOP = 4）在 espeak 里 **只播 WAV**：
        //   synthesize.c:1276-1281 `case phFRICATIVE: DoSample3(...)` 没有 DoSpect2；
        //   塞音同理（:1246-1275）。它们的程序码里虽然也能找到 FMT 指令，但那是
        //   给"浊化/前浊"分支用的，正常发声路径不走 —— 拿它当共振峰帧会把
        //   /ts/ 读成一串嗡嗡的元音（zh_hecheng 开头那段"噪声 + 共振峰"就是这么来的）。
        //   浊擦音（7）与浊塞音（5）才是 "FMT + addWav" 的混音，两者都要。
        const bool only_wave = (t.type == 4 || t.type == 6);
        if (!only_wave) {
            const size_t fmt = data.FmtAddr(t.table, t.index_in_table);
            if (fmt) {
                espk::Seq seq = data.ReadSeq(fmt);
                s.frames = seq.frames;
            }
        }
        s.dur_ms = PhonemeDurationMs(t, s.frames) / std::max(0.2, o.speed);
        s.wav_only = s.frames.empty() && !espk::IsVowel(t.type);

        // espeak 的实际响度：有 WAV 的音素按 wavegen 的增益链换算峰值，
        // 帧驱动的音素按帧 rms 换算（见 kRmsRef 的注释）。
        uint8_t wparam = 0;
        const espk::WaveInfo w = data.Wave(t.table, t.index_in_table, &wparam);
        if (w.ok && w.rms > 0) {
            const double amp_pct = (wparam == 0) ? 100.0 : wparam;
            // wavegen.c:1007-1009 + voices.c:282 + wavegen.c:58 + synthesize.c:363
            const double gain = (23.0 * 60.0 / 1024.0) * (amp_pct / 100.0);
            // ★ 用 **rms** 而不是 peak：噪声发生器是持续信号，两者要按同一口径比。
            //   按 peak 算会把擦音抬得比元音还响（zh_hecheng 的 ts. 曾到 −18.6 dBFS，
            //   而元音才 −22…−29），听起来就是"噪声盖住共振峰"。
            //   espeak 自己：元音 rms ≈ −13 dBFS，擦音 WAV 的 rms ≈ −28…−33 dBFS。
            s.wav_dbfs = 20.0 * std::log10(w.rms * gain);
            // 谱形状：无噪声方案按 e10..e90 给 4 路自反馈通道布点
            s.band = data.WaveSpectrum(t.table, t.index_in_table);
        }

        if (t.tone_table && t.has_tone) {
            const ToneShape sh = CmnTone(t.tone_name);
            s.f0_start = o.f0_base * std::pow(2.0, sh.a / 12.0);
            s.f0_mid = o.f0_base * std::pow(2.0, sh.b / 12.0);
            s.f0_end = o.f0_base * std::pow(2.0, sh.c / 12.0);
            s.has_mid = sh.has_mid;
        } else if (t.type == 2) {
            // ★ 降调必须封顶：按 1 半音/秒一路降下去，长句（>8 s）会掉到 50 Hz 以下，
            //   既不像人声也吃掉 CSM 的基频范围。espeak 的降调是按**音节数/从句**重置的，
            //   这里没有那层信息，就压到 −5 半音封底，并在从句边界（静音段）重置。
            double decl = -1.0 * (t_cursor - clause_t0) / 1000.0;
            if (decl < -5.0) decl = -5.0;
            double stress = t.stressed ? 2.5 : 0.0;
            s.f0_start = o.f0_base * std::pow(2.0, (decl + stress) / 12.0);
            s.f0_end = o.f0_base * std::pow(2.0, decl / 12.0);
        } else {
            double f = segs.empty() ? o.f0_base : segs.back().f0_end;
            s.f0_start = s.f0_end = f;
        }

        // prepause：词首的擦音/塞音/鼻音要先静一会儿（setlengths.c:420-520）
        s.gap_ms = PrepauseMs(prev_type, t, word_initial, i + 1 >= toks.size()) * pause_factor;

        t_cursor += s.gap_ms + s.dur_ms;
        prev_type = t.type;
        if (t.type != 1) word_initial = false;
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
    WritePatch(&vgm, o.cons_fb);

    std::string csv;
    csv.reserve(1 << 16);
    csv += "record,phoneme,char,block,attr,frame,tl0,tl1,tl2,tl3,kc0,kc1,kc2,kc3,"
           "timerA_index,f0_hz,f1_hz,f2_hz,f3_hz,f4_hz,start_sample,period_samples,end_flag,"
           "noise,fb_tl\n";

    unsigned record_no = 0;
    unsigned phoneme_id = 0;
    for (const Seg& s : segs) {
        const Token& t = s.tok;

        // ── 静音段：词间空隙与标点停顿 ────────────────────────────────────
        // 做法就是"4 路 TL 全 0x7F + 关噪声"，芯片只留 Timer A 在跑（CSM 仍在
        // 键控、但所有载波都被 TL 关掉），所以是真正的静音，且不额外增加状态。
        if (s.is_pause) {
            const double f0 = s.f0_start;
            const uint16_t idx = TimerAIndex(f0);
            const uint32_t n_rec =
                static_cast<uint32_t>(std::max(1.0, std::round(s.dur_ms / 1000.0 * f0)));
            if (o.noise) vgm.Reg(0x0F, 0x00);
            vgm.Reg(0x7F, 0x7F);
            if (o.cons_fb) MuteFeedback(&vgm);
            for (uint32_t k = 0; k < n_rec; k++) {
                vgm.Reg(0x10, static_cast<uint8_t>((idx >> 2) & 0xFF));
                vgm.Reg(0x11, static_cast<uint8_t>((idx & 3) | (k + 1 == n_rec ? 0x80 : 0)));
                for (int z = 0; z < 4; z++) vgm.Reg(static_cast<uint8_t>(0x60 + z), 0x7F);
                vgm.Reg(0x14, 0x9F);
                const uint32_t per = PeriodSamples(f0);
                char buf[320];
                std::snprintf(buf, sizeof(buf),
                              "%u,%u,%02X,%04X,%02X,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.1f,"
                              "%.1f,%.1f,%.1f,%.1f,%u,%u,%d,%u,%d",
                              record_no, phoneme_id, t.code, 0u, 0u, 0, 127, 127, 127, 127,
                              0u, 0u, 0u, 0u, idx, f0, 0.0, 0.0, 0.0, 0.0, vgm.samples(), per,
                              (k + 1 == n_rec) ? 1 : 0, 0u, 0);
                csv += buf;
                csv += "\n";
                vgm.Wait(per);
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
            if (o.noise) vgm.Reg(0x0F, 0x00);
            vgm.Reg(0x7F, 0x7F);
            if (o.cons_fb) MuteFeedback(&vgm);
            for (uint32_t k = 0; k < gn; k++) {
                vgm.Reg(0x10, static_cast<uint8_t>((gidx >> 2) & 0xFF));
                vgm.Reg(0x11, static_cast<uint8_t>((gidx & 3) | (k + 1 == gn ? 0x80 : 0)));
                for (int z = 0; z < 4; z++) vgm.Reg(static_cast<uint8_t>(0x60 + z), 0x7F);
                vgm.Reg(0x14, 0x9F);
                const uint32_t per = PeriodSamples(s.f0_start);
                char buf[320];
                std::snprintf(buf, sizeof(buf),
                              "%u,%u,%02X,%04X,%02X,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.1f,"
                              "%.1f,%.1f,%.1f,%.1f,%u,%u,%d,%u,%d",
                              record_no, phoneme_id, 0u, 0u, 0u, 0, 127, 127, 127, 127, 0u, 0u,
                              0u, 0u, gidx, s.f0_start, 0.0, 0.0, 0.0, 0.0, vgm.samples(), per,
                              (k + 1 == gn) ? 1 : 0, 0u, 0);
                csv += buf;
                csv += "\n";
                vgm.Wait(per);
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
                    wav_only ? (o.cons_fb ? "  (WAV -> 4ch feedback)" : "  (WAV -> noise)")
                             : "");

        const int noise_period = NoisePeriodFor(t.name);
        if (o.noise && fric) {
            vgm.Reg(0x0F, static_cast<uint8_t>(0x80 | (noise_period & 0x1F)));
        } else if (o.noise) {
            vgm.Reg(0x0F, 0x00);
            vgm.Reg(0x7F, 0x7F);
        }
        // 无噪声模式：ch4..ch7 是常开的混沌源，不是擦音的段必须显式关掉，
        // 否则上一段擦音的尾音会一直盖在元音上。
        if (o.cons_fb && !fric) MuteFeedback(&vgm);

        // 擦音的绝对电平（RMS 口径，与元音同口径比较）：
        //   espeak 的擦音 WAV 乘完增益链（×1.348）之后 rms 约 −27…−33 dBFS，
        //   而 **espeak 自己的元音** rms 约 −13 dBFS ⇒ 擦音比元音低 14…20 dB。
        //   ★ 但我们的元音落在 −22…−29 dBFS（实测中位 ≈ −24），比 espeak 低约 11 dB
        //     —— 因为 CSM 只搬 F1..F4 四路载波，拿不到 espeak 那 8 个峰的完整谐波和。
        //     如果噪声照 espeak 的**绝对**电平写，它就只比我们的元音低 2 dB，
        //     听感上仍然是"噪声盖住共振峰"（实测：修完线性律后 ts. −26.7、
        //     元音 −23…−29，几乎齐平）。所以把擦音一起下移 11 dB，
        //     保住的是 **比值**（espeak 里擦音比元音低 ~21 dB），这才是用户要的
        //     "照它的比值标定"。
        constexpr double kConsonantTrimDb = -11.0;
        double noise_dbfs = s.wav_dbfs + kConsonantTrimDb;
        if (s.wav_dbfs <= -60.0) noise_dbfs = -42.0;  // 测不到 WAV 时：比元音低 ~17 dB

        // 无噪声辅音：按 espeak 那条 WAV 的谱给 ch4..ch7 布点，M1 的 TL 定音色。
        // 整段开头设一次即可（M1/C1 的 TL 在段内只在 C1 上逐记录更新响度）。
        const FbPlan fb_plan =
            (o.cons_fb && fric) ? FbPlanFor(s.band, s.wav_dbfs, noise_dbfs) : FbPlan{};
        if (o.cons_fb && fric && !fb_plan.ok)
            std::fprintf(stderr,
                         "  warn: %s has no usable WAV band (e10 %.0f e50 %.0f e90 %.0f ok %d)\n",
                         t.name.c_str(), s.band.e10, s.band.e50, s.band.e90, s.band.ok ? 1 : 0);
        if (fb_plan.ok) {
            for (int k = 0; k < 4; k++) {
                const int ch = 4 + k;
                vgm.Reg(static_cast<uint8_t>(0x28 + ch), static_cast<uint8_t>(fb_plan.kc[k]));
                vgm.Reg(static_cast<uint8_t>(0x60 + ch), static_cast<uint8_t>(fb_plan.m1_tl));
                vgm.Reg(static_cast<uint8_t>(0x50 + ch),
                        static_cast<uint8_t>(fb_plan.mul[k] & 0x0F));
            }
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
                // ★ 帧间线性插值（espeak 在 wavegen.c:753 每 64 样本推进一次，
                //   所以关键帧之间是斜坡而不是台阶），再把 rms 作为整体包络加到 TL 上。
                const FrameSample fs = SampleFrames(s.frames, u);
                double rms_peak = 0;
                for (const auto& f : s.frames)
                    if (f.rms > rms_peak) rms_peak = f.rms;
                const int rms_off = RmsToTlOffset(fs.rms, rms_peak);
                for (int z = 0; z < 4; z++) {
                    double hz = fs.ffreq[z];
                    // ★ CSM 的谱只有 F0 的谐波，没有任何能量落在 F0 以下。
                    //   espeak 的某些辅音（如 en 的 /t/）F1 只有 116 Hz，比 F0 还低，
                    //   直接映射过去就是"共振峰在基频之下"，整段几乎无声。
                    //   所以把低于 1.25·F0 的共振峰抬到 1.25·F0（合成器常规做法）。
                    if (hz > 0 && hz < 1.25 * f0) hz = 1.25 * f0;
                    if (hz < 60.0 || fs.fheight[z] <= 0.5) {
                        tl[z] = 127;
                        continue;
                    }
                    kc[z] = HzToKc(hz);
                    const int g = o.formant_gain + (voiced_fric ? 18 : 0) + rms_off;
                    tl[z] = HeightToTl(static_cast<int>(std::lround(fs.fheight[z])), g);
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
                vgm.Reg(0x7F, static_cast<uint8_t>(NoiseTlForLevel(dbfs)));
            }

            // 无噪声辅音：C1 的 TL 逐记录更新（响度包络），KC 在段首已设好。
            // C1 = OP2 → 0x60 + 2*8 + ch = 0x70 + ch（见 op*8+ch 布局）。
            uint8_t c1_tl_now = 127;
            if (fb_plan.ok) {
                double dbfs = noise_dbfs;
                if (!s.frames.empty()) {
                    const double r = SampleFrames(s.frames, u).rms;
                    double peak = 0;
                    for (const auto& f : s.frames)
                        if (f.rms > peak) peak = f.rms;
                    if (r > 0.5 && peak > 0.5)
                        dbfs += 20.0 * std::log10(std::clamp(r / peak, 0.3, 1.0));
                }
                const double want = std::min(dbfs, static_cast<double>(fb_plan.c1_tl) * 0.7526 - 60.0);
                (void)want;
                int tl_c1 = static_cast<int>(std::lround(
                    fb_plan.c1_tl - (dbfs - noise_dbfs) / 0.7526));
                tl_c1 = std::clamp(tl_c1, 0, 127);
                c1_tl_now = static_cast<uint8_t>(tl_c1);
                for (int z = 0; z < 4; z++)
                    vgm.Reg(static_cast<uint8_t>(0x70 + 4 + z), c1_tl_now);
            }

            vgm.Reg(0x10, static_cast<uint8_t>((idx >> 2) & 0xFF));
            vgm.Reg(0x11, static_cast<uint8_t>((idx & 3) | (k + 1 == n_rec ? 0x80 : 0)));
            for (int z = 0; z < 4; z++) vgm.Reg(static_cast<uint8_t>(0x28 + z), kc[z]);
            for (int z = 0; z < 4; z++)
                vgm.Reg(static_cast<uint8_t>(0x60 + z), static_cast<uint8_t>(tl[z]));
            vgm.Reg(0x14, 0x9F);

            const uint32_t per = PeriodSamples(f0);
            char buf[384];
            std::snprintf(buf, sizeof(buf),
                          "%u,%u,%02X,%04X,%02X,%d,%d,%d,%d,%d,%u,%u,%u,%u,%u,%.1f,"
                          "%.1f,%.1f,%.1f,%.1f,%u,%u,%d,%u,%d",
                          record_no, phoneme_id, t.code, 0u, 0u, frame_ix, tl[0], tl[1], tl[2],
                          tl[3], kc[0], kc[1], kc[2], kc[3], idx, f0, KcToHz(kc[0]),
                          KcToHz(kc[1]), KcToHz(kc[2]), KcToHz(kc[3]), vgm.samples(), per,
                          (k + 1 == n_rec) ? 1 : 0,
                          (o.noise && fric) ? (noise_period + 1) : 0,
                          fb_plan.ok ? (c1_tl_now + 1) : 0);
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