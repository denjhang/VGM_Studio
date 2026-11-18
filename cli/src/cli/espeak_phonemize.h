// espeak_phonemize.h —— 进程内调用 libespeak-ng 做文本 → 音素串。
//
// 为什么要改成进程内：原来靠 `cmd.exe` 跑 espeak-ng.exe + 临时 .bat + 临时 txt，
// 一次合成要 fork 三次、还依赖 CWD 和路径转义。改成直接链 libespeak-ng.a 之后，
// 一次调用就能拿到**每个从句**的音素串 + 停顿时长 + 语调类型（这三样原来
// 只有音素串能从 -x 里看到，停顿和语调要回去猜原文标点）。
//
// 关键 API（src/include/espeak-ng/speak_lib.h）：
//   espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, <dir containing espeak-ng-data>,
//                     espeakINITIALIZE_DONT_EXIT)      → 返回采样率
//   espeak_SetVoiceByName("cmn")  /  ("cmn+f3")        → 0 = OK
//   espeak_TextToPhonemesWithTerminator(&p, espeakCHARS_UTF8,
//                                        espeakPHONEMES_SHOW, &terminator)
//       ★ 一次只翻一个从句；p 会被推进，翻完置 NULL。
//       ★ 返回的 terminator 就是 readclause.h 的 CLAUSE_* 位域：
//           bits 0-11  pause（×10 ms）/ bits 12-14 intonation / bits 16-19 type
//         ⇒ 停顿时长和语调**不用再猜**（translate.c:1157、1142-1149）。
#pragma once

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
//与实际构建一致：静态库要把符号当导出（否则 ESPEAK_API 展开成 dllimport）
#ifndef LIBESPEAK_NG_EXPORT
#define LIBESPEAK_NG_EXPORT 1
#endif
#endif

extern "C" {
#include "espeak-ng/speak_lib.h"
}

namespace espk {

// 一个从句的翻译结果
struct Clause {
    std::string phonemes;
    int pause_ms = 10;      // (terminator & CLAUSE_PAUSE) * 10；文末 espeak 给 10
    int intonation = 0;     // 0 陈述 / 1 逗号 / 2 疑问 / 3 感叹 / 4 无
    int type = 0;           // 0 none / 4 clause / 8 sentence（CLAUSE_TYPE 的高位）
    std::string voice;      // 实际用的声库（混写时可能是子声库）
};

class Phonemizer {
public:
    // data_dir 是 espeak-ng-data 本身；path 参数要它的父目录。
    bool Init(const std::string& data_dir, std::string* err) {
        std::string parent = data_dir;
        const size_t slash = parent.find_last_of("/\\");
        if (slash != std::string::npos)
            parent = parent.substr(0, slash);
        else
            parent = ".";
        data_dir_ = data_dir;
        parent_ = parent;
        const int rate =
            espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, parent.c_str(),
                              espeakINITIALIZE_DONT_EXIT);
        if (rate <= 0) {
            if (err) *err = "espeak_Initialize failed (bad --data path: " + parent + ")";
            return false;
        }
        samplerate_ = rate;
        inited_ = true;
        return true;
    }

    ~Phonemizer() {
        if (inited_) espeak_Terminate();
    }

    Phonemizer() = default;
    Phonemizer(const Phonemizer&) = delete;
    Phonemizer& operator=(const Phonemizer&) = delete;
    int samplerate() const { return samplerate_; }

    bool SetVoice(const std::string& voice, std::string* err) {
        const espeak_ERROR rc = espeak_SetVoiceByName(voice.c_str());
        if (rc != 0) {
            if (err) *err = "espeak cannot select voice '" + voice + "'";
            return false;
        }
        return true;
    }

    // 语速/音高/音域/词间隔 —— 与 espeak 命令行 -s/-p/-R/-g 等价
    // （espeak-ng.c:676-689 的 SetParameter 调用，与这里一一对应）。
    // ★ 必须设，否则音素串里的 stress 标记与实际时长会对不上。
    void SetParameters(int wpm, int pitch, int range, int wordgap) {
        espeak_SetParameter(espeakRATE, wpm, 0);
        espeak_SetParameter(espeakPITCH, pitch, 0);
        espeak_SetParameter(espeakRANGE, range, 0);
        espeak_SetParameter(espeakWORDGAP, wordgap, 0);
    }

    // 翻一段文本（可以含多个句子/从句），按从句返回。
    // ★ 调用方必须保证 voice 已经设置好。
    std::vector<Clause> Phonemize(const std::string& text, const std::string& voice) {
        std::vector<Clause> out;
        if (text.empty()) return out;
        // ★ espeak 的 TextToPhonemes 是按 "以 0 结尾的 C 字符串" 工作的，
        //   所以每次翻译都要给它一整段，指针往里推进。
        std::string buf = text;
        if (buf.back() != '\n') buf.push_back('\n');
        const char* p = buf.c_str();
        int guard = 0;
        while (p != nullptr && *p != 0 && guard++ < 4096) {
            int term = 0;
            const char* ph = espeak_TextToPhonemesWithTerminator(
                reinterpret_cast<const void**>(&p), espeakCHARS_UTF8, espeakPHONEMES_SHOW, &term);
            if (ph == nullptr) break;
            Clause c;
            c.phonemes = ph;
            c.pause_ms = (term & 0x0FFF) * 10;
            if (term & 0x00800000) c.pause_ms *= 32;  // CLAUSE_PAUSE_LONG
            c.intonation = (term >> 12) & 0x7;
            c.type = (term >> 16) & 0xF;
            c.voice = voice;
            if (!c.phonemes.empty()) out.push_back(std::move(c));
        }
        return out;
    }

private:
    bool inited_ = false;
    int samplerate_ = 22050;
    std::string data_dir_;
    std::string parent_;
};

}  // namespace espk
