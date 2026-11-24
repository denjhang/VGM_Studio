// SpeechCheck —— CSM 语音 WAV 的自动验收（从 wavcheck 的 main 里抽出来的库）。
//
// 检查项（任何一项不过 → failures > 0）：
//   1. WAV 头合法，采样率/位深/声道数正确
//   2. 不是静音、不削波、留有余量
//   3. 每一段音素都有能量（按 CSV 的 start_sample / period_samples 切段）
//   4. 基频 F0 对得上：自相关估出的 F0 ≈ CSV 里 Timer A 周期倒数
//   5. 每个共振峰真的被激发：期望 KC 频率附近带内的峰值高于全带中位数
//   6. 段与段之间确实不同
//
// 只依赖标准库：自己解 RIFF/WAVE，自己做 radix-2 FFT。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace speech {

struct Wav {
    int channels = 0;
    int bits = 0;
    int rate = 0;
    int frames = 0;
    std::vector<double> mono;   // -1..1
};

bool ReadWav(const std::string& path, Wav* w, std::string* err);

// csm 侧写出的"应然寄存器表"。字段含义见 docs/CX5M-CSM-VGM-OUTPUT.md。
// CSV 的列由**表头**决定，所以 4 通道与 8 通道两种产物都能读：
//   4 通道（v1/v2/v3 默认）：tl0..tl3 / kc0..kc3 / f1..f4 / ... / noise,aux
//   8 通道（--channels 8）  ：tl0..tl7 / kc0..kc7 / f1..f7 / ... / noise,aux,nch
// 缺 nch 列时按 4 处理（老文件）。
struct CsvRow {
    static const int kMax = 8;
    unsigned record = 0;
    unsigned phoneme = 0;
    unsigned char_code = 0;
    unsigned block = 0;
    unsigned attr = 0;
    unsigned frame = 0;
    int tl[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    int kc[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    int index = 0;
    double f0 = 0;
    double formant[kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    unsigned start = 0;
    unsigned period = 0;
    int end_flag = 0;
    int noise = 0;   // 0 = 无噪声，n>0 = ch7 噪声周期档 n−1
    int aux = 0;     // >0 = 辅音复用同一批 CSM 载波
    int nch = 4;     // 本文件用了几个共振峰通道
};

std::vector<CsvRow> ReadCsv(const std::string& path);

struct CheckResult {
    int checks = 0;
    int failures = 0;
    std::string report;   // 人读的逐项报告（与旧 wavcheck 的 stdout 相同）
};

CheckResult RunChecks(const Wav& w, const std::vector<CsvRow>& rows,
                      bool bg_music = false);
// bg_music = true：录音里除语音外还有一条 BGM（txt2vgm --chip opl3 --music）。
// 那样"静音块必须 < −40 dBFS"与"相邻两段必须不同"两条不成立 —— 停顿里也有
// 音乐，两个停顿段的差别只取决于音乐。其余判据（能量 / F0 / 共振峰）照旧。

}  // namespace speech
