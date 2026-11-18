// espeak_voice.h —— 读 espeak-ng 的 voice 文件（语言 + !v 变体），并把 SetSpeed()
// 从 setlengths.c 端口过来。
//
// 为什么要这个文件：espeak-ng 的"声音角色"不是参数，而是**文件**——
//   espeak-ng-data/lang/<语系>/<语言>     base voice（pitch / intonation / tunes）
//   espeak-ng-data/voices/!v/<变体名>     变体（pitch / formant / stressAmp / …）
// 所以 --voice f3 的实现就是"读 !v/f3，覆盖 base voice 的 voice_t"，
// 不自己发明任何音高/共振峰曲线。
//
// 源码对照（全部是逐条搬，不是拟合）：
//   voices.c:270-314   VoiceReset()：默认 pitch_base=(80−9)<<12、pitch_range=(118−80)*108、
//                      默认 formant freq/height/width = 256、默认 height 表见 kDefaultHeight
//   voices.c:604-614   `pitch a b`  → pitch_base=(a−9)<<12, pitch_range=(b−a)*108
//   voices.c:329-357   `formant n f h w add` → freq=f*2.56, height=h*2.56, width=w*2.56
//   voices.c:640-660   `flutter` / `roughness` / `consonants` / `speed`
//   langopts.c:106-145 `stressAmp` / `stressLength` / `stressAdd`
//   setlengths.c:49-280 SetSpeed / SetSpeedFactors / SetSpeedMods
//   wavegen.c:221-234  pitch_adjust_tab[pitch]（0..101）
//   wavegen.c:1150-1177 SetPitch2：把 (pitch,range) 参数合成 base/range
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace espk {

// voices.c:260-263 的 default_heights[] * 2 —— 语音文件的 height 百分比就是对着它算的
inline const int* DefaultHeights() {
    // voices.c:261 `default_heights[] = {130,128,120,116,100,100,128,128,128}`，
    // 紧接着 voice->height[pk] = default_heights[pk]*2（voices.c:301-303）
    static const int h[9] = {260, 256, 240, 232, 200, 200, 256, 256, 256};
    return h;
}

struct Formant {
    int freq_x256 = 256;    // 100% = 256
    int height_x256 = 256;  // 100% = 256（默认表 = default_heights * 2）
    int width_x256 = 256;
    int freqadd = 0;        // Hz
    bool set = false;
};

struct VoiceParams {
    bool ok = false;
    std::string identifier;   // "cmn" / "cmn+f3"
    std::string name;
    int pitch1 = 80, pitch2 = 118;          // voices.c:270（默认 80 118）
    int speed_percent = 100;
    int consonant_amp = 90, consonant_ampv = 100;
    // ★ 与 voice_t 的 freq[]/height[] 对齐：voice 文件里的百分比是相对 256 的，
    //   默认 256（=100%）。height 的默认表见 DefaultHeights()。
    Formant formant[9];
    // translator 侧（变体不会重置它，VoiceReset 不碰 translator）
    int stress_amps[8] = {18, 18, 20, 20, 20, 22, 22, 20};
    int stress_lengths[8] = {182, 140, 220, 220, 220, 240, 260, 280};
    int intonation = -1;                    // `intonation N`（-1 = 没写）
    // `tunes s1 c1 q1 e1` —— ★ 存的是 **名字**，不是数字：espeak 的 LookupTune()
    // 到 intonations 数据文件里按名字找记录号（langopts.c:217-226），
    // 所以 "s1" 的编号取决于 espeak-ng-data/intonations 的内容，不能写死。
    std::string tunes[4];

    // 把一个共振峰按 voice 参数缩放（wavegen.c:1261-1274）：
    //   freq   = ffreq * v->freq[ix]  + v->freqadd[ix]*256     （<<8 定点）
    //   height = fheight * v->height[ix]
    // 另外 SetPitchFormants()（wavegen.c:1045-1070）在 -p > 50 时把 freq[0..5]
    // 再乘 (1 + 25*(p-50)/50/256)，并把 F0/F1 的 height 压低一点。
    void ScaleFormant(int pitch_param, int ix, double* hz, double* height) const {
        const Formant& f = formant[ix];
        if (hz) {
            double v = *hz * f.freq_x256 / 256.0 + f.freqadd;
            if (pitch_param > 50 && ix <= 5) {
                const int p = std::min(pitch_param, 101);
                v *= (256 + (25 * (p - 50)) / 50) / 256.0;
            }
            *hz = v;
        }
        if (height) *height = *height * f.height_x256 / 256.0;
    }
};

struct SpeedParams {
    int wpm = 175;
    int len_speeds[3] = {87, 80, 78};
    int wav_factor = 211;             // /256
    int pause_factor = 193;           // /256
    int clause_pause_factor = 193;    // /256，下限 16
    int min_pause = 5;                // ms
    int lenmod_factor = 110;
    int lenmod2_factor = 100;
    int min_sample_len = 450;
};

namespace detail {

// setlengths.c:49-107。注释是"每行第一个 wpm"（80,85,90,…），
// 所以 175 wpm → index 175−80 = 95 → 87。
inline int SpeedLookup(int wpm) {
    static const unsigned char tab[] = {
        255, 255, 255, 255, 255, 253, 249, 245, 242, 238, 235, 232, 228, 225, 222, 218,
        216, 213, 210, 207, 204, 201, 198, 196, 193, 191, 188, 186, 183, 181, 179, 176,
        174, 172, 169, 168, 165, 163, 161, 159, 158, 155, 153, 152, 150, 148, 146, 145,
        143, 141, 139, 137, 136, 135, 133, 131, 130, 129, 127, 126, 124, 123, 122, 120,
        119, 118, 117, 115, 114, 113, 112, 111, 110, 109, 107, 106, 105, 104, 103, 102,
        101, 100,  99,  98,  97,  96,  95,  94,  93,  92,  91,  90,  89,  89,  88,  87,
         86,  85,  84,  83,  82,  82,  81,  80,  80,  79,  78,  77,  76,  76,  75,  75,
         74,  73,  72,  71,  71,  70,  69,  69,  68,  67,  67,  66,  66,  65,  64,  64,
         63,  62,  62,  61,  61,  60,  59,  59,  58,  58,  57,  57,  56,  56,  55,  54,
         54,  53,  53,  52,  52,  52,  51,  50,  50,  49,  49,  48,  48,  47,  47,  46,
         46,  46,  45,  45,  44,  44,  44,  43,  43,  42,  41,  40,  40,  40,  39,  39,
         39,  38,  38,  38,  37,  37,  37,  36,  36,  35,  35,  35,  35,  34,  34,  34,
         33,  33,  33,  32,  32,  31,  31,  31,  30,  30,  30,  29,  29,  29,  29,  28,
         28,  27,  27,  27,  27,  26,  26,  26,  26,  25,  25,  25,  24,  24,  24,  24,
         23,  23,  23,  22,  22,  22,  21,  21,  21,  21,  20,  20,  20,  20,  19,  19,
         19,  18,  18,  17,  17,  17,  16,  16,  16,  16,  16,  16,  15,  15,  15,  15,
         14,  14,  14,  13,  13,  13,  12,  12,  12,  12,  11,  11,  11,  11,  10,  10,
         10,   9,   9,   9,   8,   8,   8};
    const int n = static_cast<int>(sizeof(tab) / sizeof(tab[0]));
    int ix = std::clamp(wpm, 80, 359) - 80;
    if (ix >= n) ix = n - 1;
    return tab[ix];
}

// wavegen.c:221-234
inline int PitchAdjust(int p) {
    static const unsigned char tab[102] = {
         64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,  78,  79,
         80,  81,  82,  83,  84,  86,  87,  88,  89,  91,  92,  93,  94,  96,  97,  98,
        100, 101, 103, 104, 105, 107, 108, 110, 111, 113, 115, 116, 118, 119, 121, 123,
        124, 126, 128, 130, 132, 133, 135, 137, 139, 141, 143, 145, 147, 149, 151, 153,
        155, 158, 160, 162, 164, 167, 169, 171, 174, 176, 179, 181, 184, 186, 189, 191,
        194, 197, 199, 202, 205, 208, 211, 214, 217, 220, 223, 226, 229, 232, 236, 239,
        242, 246, 249, 252, 254, 255};
    return tab[std::clamp(p, 0, 101)];
}

}  // namespace detail

// setlengths.c:140-280。voice 的 `speed N` 是百分比，先乘到 wpm 上。
inline SpeedParams SpeedFor(int wpm, int voice_speed_percent) {
    SpeedParams s;
    if (wpm <= 0) wpm = 175;
    if (voice_speed_percent > 0) wpm = wpm * voice_speed_percent / 100;
    s.wpm = wpm;

    int x = detail::SpeedLookup(wpm);
    if (wpm >= 380) x = 7;
    if (wpm >= 400) x = 6;

    const int speedf[3] = {256, 238, 232};  // voices.c:312-314
    for (int i = 0; i < 3; i++) s.len_speeds[i] = x * speedf[i] / 256;
    if (x <= 7) {
        s.len_speeds[0] = x;
        s.len_speeds[1] = s.len_speeds[2] = x - 1;
    }

    const int s1 = x * speedf[0] / 256;
    if (wpm >= 170)
        s.wav_factor = 110 + (150 * s1) / 128;
    else
        s.wav_factor = 128 + (128 * s1) / 130;

    s.pause_factor = (256 * s1) / 115;
    s.clause_pause_factor = s.pause_factor < 16 ? 16 : s.pause_factor;

    if (wpm > 350) {
        s.lenmod_factor = 85 - (wpm - 350) / 3;
        s.lenmod2_factor = 60 - (wpm - 350) / 8;
    } else if (wpm > 250) {
        s.lenmod_factor = 110 - (wpm - 250) / 4;
        s.lenmod2_factor = 110 - (wpm - 250) / 2;
    }

    if (wpm >= 390) {
        s.min_sample_len = 450 - (wpm - 400) / 2;
        if (wpm > 440) s.min_sample_len = 420 - (wpm - 440);
    }
    return s;
}

// wavegen.c:1150-1177 + wavegen.c:1195-1198
//   base  = pitch_base * pitch_adjust_tab[pitch]/128
//   range = pitch_range * R/50          （R 默认 50，见 embedded_default）
//   base -= (range - pitch_range)*18
//   Hz<<12 = (env·(p1 + v·(p2−p1)/256)·range/2 >> 8) + base
struct PitchCtx {
    double base = 290816.0;   // Hz << 12
    double range = 4104.0;
    bool ok = false;

    // v ∈ [0,255]：音素包络采样点；p1/p2：pitch 单位（0..255）
    double Hz(int p1, int p2, int v) const {
        const double p = p1 + (p2 - p1) * (v / 256.0);
        double hz = (base + p * range / 2.0) / 4096.0;
        if (hz < 25.0) hz = 25.0;
        return hz;
    }
};

inline PitchCtx MakePitchCtx(const VoiceParams& v, int pitch_param, int range_param) {
    PitchCtx c;
    c.ok = true;
    const double pb = static_cast<double>((v.pitch1 - 9) << 12);
    const double pr = static_cast<double>((v.pitch2 - v.pitch1) * 108);
    double base = pb * detail::PitchAdjust(pitch_param) / 128.0;
    double range = pr * range_param / 50.0;
    base -= (range - pr) * 18.0;
    c.base = base;
    c.range = range;
    (void)v;
    return c;
}

namespace detail {

// espeak-ng-data/lang 下面按语系分目录（gmw/en、sit/cmn、jpx/ja …）。
// 找 voice 文件就是"按文件名找"，不硬编码语系目录。
inline bool FindLangFile(const std::string& data_dir, const std::string& lang,
                         std::string* out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::path(data_dir) / "lang";
    if (!fs::exists(root, ec)) return false;
    std::string want = lang;
    // 允许 "en-gb" 这种带地区的写法：先按原名找，再退到第一个 '-' 之前
    std::vector<std::string> cands{lang};
    const size_t dash = lang.find('-');
    if (dash != std::string::npos) cands.push_back(lang.substr(0, dash));
    for (const std::string& c : cands) {
        for (auto it = fs::recursive_directory_iterator(root, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            if (it->path().filename().string() == c) {
                *out = it->path().string();
                return true;
            }
        }
        if (ec) return false;
    }
    (void)want;
    return false;
}

inline bool FindVariantFile(const std::string& data_dir, const std::string& name,
                            std::string* out) {
    namespace fs = std::filesystem;
    std::string n = name;
    if (!n.empty() && n[0] == '+') n.erase(0, 1);
    // `+3` → m3、`+13` → f3（voices.c:807-812）
    if (!n.empty() && n.find_first_not_of("0123456789") == std::string::npos) {
        const int num = std::atoi(n.c_str());
        const bool female = num >= 10;
        const int ix = female ? num - 10 : num;
        n = std::string(female ? "f" : "m") + static_cast<char>('0' + ix);
    }
    std::error_code ec;
    fs::path p = fs::path(data_dir) / "voices" / "!v" / n;
    if (fs::exists(p, ec)) {
        *out = p.string();
        return true;
    }
    // 大小写不敏感兜底（Linux 上写 "Alex"，Windows 上文件名可能是 alex）
    const fs::path dir = fs::path(data_dir) / "voices" / "!v";
    if (!fs::exists(dir, ec)) return false;
    std::string lower = n;
    for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (auto it = fs::directory_iterator(dir, ec); it != fs::directory_iterator();
         it.increment(ec)) {
        if (ec) break;
        std::string f = it->path().filename().string();
        std::string fl = f;
        for (char& ch : fl) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (fl == lower) {
            *out = it->path().string();
            return true;
        }
    }
    return false;
}

// 剥掉注释、行首尾空白
inline std::string TrimLine(const char* s) {
    std::string r;
    for (; *s; s++) {
        if (*s == '/' && s[1] == '/') break;
        r.push_back(*s);
    }
    size_t a = r.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = r.find_last_not_of(" \t\r\n");
    return r.substr(a, b - a + 1);
}

inline int ReadInts(const char* p, int* out, int maxn) {
    int n = 0;
    while (*p && n < maxn) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p < '0' || *p > '9') {
            if (*p == '-') break;  // 负数在 voice 文件里没有意义
            if (*p == 0) break;
            p++;
            continue;
        }
        out[n++] = static_cast<int>(std::strtol(p, const_cast<char**>(&p), 10));
    }
    return n;
}

}  // namespace detail

// 读一个 voice 文件并合并到 v。
//   is_variant=false：base voice（语言），stress 数组在这里定下来
//   is_variant=true ：变体，voice_t 已被重置成默认值（调用方负责），这里只覆盖
inline bool LoadVoiceFile(const std::string& path, bool is_variant, VoiceParams* v) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        const std::string t = detail::TrimLine(line);
        if (t.empty()) continue;
        const size_t sp = t.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        const std::string key = t.substr(0, sp);
        const char* val = t.c_str() + sp;
        int nums[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};

        if (key == "pitch") {
            if (detail::ReadInts(val, nums, 2) == 2) {
                v->pitch1 = std::clamp(nums[0], 0, 1000);
                v->pitch2 = std::clamp(nums[1], 0, 1000);
            }
        } else if (key == "formant") {
            // formant <n> <freq%> <height%> <width%> [freqadd]
            const int n = detail::ReadInts(val, nums, 5);
            if (n >= 3 && nums[0] >= 0 && nums[0] <= 8) {
                Formant& fm = v->formant[nums[0]];
                fm.freq_x256 = static_cast<int>(std::lround(nums[1] * 2.56001));
                fm.height_x256 = static_cast<int>(std::lround(nums[2] * 2.56001));
                fm.width_x256 = static_cast<int>(std::lround(nums[3] * 2.56001));
                fm.freqadd = (n >= 5) ? nums[4] : 0;
                fm.set = true;
            }
        } else if (key == "speed") {
            detail::ReadInts(val, nums, 1);
            v->speed_percent = nums[0] > 0 ? nums[0] : 100;
        } else if (key == "consonants") {
            const int n = detail::ReadInts(val, nums, 2);
            if (n >= 1) v->consonant_amp = nums[0];
            if (n >= 2) v->consonant_ampv = nums[1];
        } else if (key == "stressAmp") {
            const int n = detail::ReadInts(val, nums, 8);
            for (int i = 0; i < n; i++) v->stress_amps[i] = nums[i];
        } else if (key == "stressLength") {
            const int n = detail::ReadInts(val, nums, 8);
            for (int i = 0; i < n; i++) v->stress_lengths[i] = nums[i];
        } else if (key == "stressAdd") {
            const int n = detail::ReadInts(val, nums, 8);
            for (int i = 0; i < n; i++) v->stress_lengths[i] += nums[i];
        } else if (key == "intonation") {
            detail::ReadInts(val, nums, 1);
            v->intonation = nums[0];
        } else if (key == "tunes") {
            // tunes s1 c1 q1 e1 —— 四个语调名，交给 LoadIntonations() 换成记录号
            const char* p = val;
            int slot = 0;
            while (*p && slot < 4) {
                while (*p == ' ' || *p == '\t') p++;
                if (!*p) break;
                const char* start = p;
                while (*p && *p != ' ' && *p != '\t') p++;
                v->tunes[slot++] = std::string(start, static_cast<size_t>(p - start));
            }
        } else if (key == "name") {
            std::string s(val);
            size_t a = s.find_first_not_of(" \t");
            if (a != std::string::npos) v->name = s.substr(a);
        }
    }
    std::fclose(f);
    v->ok = true;
    (void)is_variant;
    return true;
}

// 读 base voice（语言文件），并把 voice_t 复位成默认值（voices.c:260-314）。
inline bool LoadLangVoice(const std::string& data_dir, const std::string& lang,
                          VoiceParams* v, std::string* err) {
    *v = VoiceParams();
    std::string path;
    if (!detail::FindLangFile(data_dir, lang, &path)) {
        if (err) *err = "no voice file for language '" + lang + "' under " + data_dir + "/lang";
        return false;
    }
    v->identifier = lang;
    // VoiceReset：height 的默认值是 default_heights[]*2（voices.c:261 + 301-303），
    // 不是统一 256 —— 100% 是相对默认表算的，所以这里按表初始化。
    for (int i = 0; i < 9; i++) v->formant[i].height_x256 = DefaultHeights()[i];
    if (!LoadVoiceFile(path, false, v)) {
        if (err) *err = "cannot read " + path;
        return false;
    }
    return true;
}

// 叠加变体。voice_t 部分先复位成默认，再读变体文件；translator 部分（stress*
// 与 intonation/tunes）保持 base 的值，变体写了就覆盖 —— 与 LoadVoice(tone_only=2) 一致。
inline bool ApplyVoiceVariant(const std::string& data_dir, const std::string& variant,
                              VoiceParams* v, std::string* err) {
    std::string path;
    if (!detail::FindVariantFile(data_dir, variant, &path)) {
        if (err) *err = "no voice variant '" + variant + "' under " + data_dir + "/voices/!v";
        return false;
    }
    const VoiceParams base = *v;
    // VoiceReset：pitch / formant / speed / consonants 回到默认
    v->pitch1 = 80;
    v->pitch2 = 118;
    v->speed_percent = 100;
    v->consonant_amp = 90;
    v->consonant_ampv = 100;
    for (int i = 0; i < 9; i++) {
        v->formant[i] = Formant();
        v->formant[i].height_x256 = DefaultHeights()[i];
    }
    if (!LoadVoiceFile(path, true, v)) {
        if (err) *err = "cannot read " + path;
        return false;
    }
    // translator 侧保持 base 的设定（变体没写的部分）
    for (int i = 0; i < 8; i++) {
        if (v->stress_amps[i] == VoiceParams().stress_amps[i] &&
            base.stress_amps[i] != VoiceParams().stress_amps[i])
            v->stress_amps[i] = base.stress_amps[i];
        if (v->stress_lengths[i] == VoiceParams().stress_lengths[i] &&
            base.stress_lengths[i] != VoiceParams().stress_lengths[i])
            v->stress_lengths[i] = base.stress_lengths[i];
    }
    if (v->intonation < 0) v->intonation = base.intonation;
    for (int i = 0; i < 4; i++)
        if (v->tunes[i].empty()) v->tunes[i] = base.tunes[i];
    v->identifier = base.identifier + "+" + variant;
    return true;
}

// 一次解析完 "cmn" / "cmn+f3" / "en+m3" 这样的 voice 规格。
inline bool ResolveVoice(const std::string& data_dir, const std::string& spec,
                         VoiceParams* v, std::string* err) {
    std::string lang = spec;
    std::string variant;
    const size_t plus = spec.find('+');
    if (plus != std::string::npos) {
        lang = spec.substr(0, plus);
        variant = spec.substr(plus + 1);
    }
    if (lang.empty()) lang = "en";
    if (!LoadLangVoice(data_dir, lang, v, err)) return false;
    if (!variant.empty()) return ApplyVoiceVariant(data_dir, variant, v, err);
    return true;
}

// 列出可用的变体（`--list-voices`）
inline std::vector<std::string> ListVariants(const std::string& data_dir) {
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path dir = fs::path(data_dir) / "voices" / "!v";
    if (!fs::exists(dir, ec)) return out;
    for (auto it = fs::directory_iterator(dir, ec); it != fs::directory_iterator();
         it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        out.push_back(it->path().filename().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace espk
