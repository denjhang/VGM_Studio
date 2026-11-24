// vgm2wav —— 任意单芯片 VGM → 16bit 立体声 WAV，进程内完成，不 fork 外部播放器。
//
// 存在的理由：**很多播放器不支持 OPL 的 CSM**。
//   · libvgm（含它的 vgm2wav、以及所有基于 libvgm 的播放器）里 `fmopl.c` 的
//     OPL Timer A 从不递减（`T[0]` 只被赋值、`timer_handler` 调用被注释）
//     ⇒ YM3812 的 CSM 永远不触发，回放恒为 −180 dBFS。
//   · 所以 OPL 的 CSM 产物没法交给"随便一个播放器"去听，必须自带渲染。
//
// 本工具用 ymfm（BSD-3，见 cli/third_party/ymfm）做渲染，三颗芯片都走同一条路径：
//   YM2151 → `CSM_TRIGGER_MASK = ALL_CHANNELS`（8 通道全部）
//   YM2203 → `CSM_TRIGGER_MASK = 1 << 2`（只 ch3）
//   YM3812 → `CSM_TRIGGER_MASK = ALL_CHANNELS`（9 通道全部）
// 突破点都在 `ymfm_fm.ipp:1549-1556`：Timer A 溢出 → `keyonoff(0xf, KEYON_CSM)`。
//
// 用法：
//   vgm2wav in.vgm                # 输出同名 .wav，44100 Hz
//   vgm2wav in.vgm out.wav        # 指定输出
//   vgm2wav in.vgm out.wav 48000  # 指定采样率
//   vgm2wav --info in.vgm         # 只打印芯片与时长，不渲染
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Utf8Path.h"        // utf8::Fopen / utf8::Args
#include "VgmRender.h"       // WriteWav16Stereo
#include "YmfmRender.h"      // RenderVgmYmfm / DetectVgmChip

namespace {

bool ReadAll(const std::string& path, std::vector<uint8_t>* out) {
    FILE* f = utf8::Fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) {
        std::fclose(f);
        return false;
    }
    out->resize(static_cast<size_t>(n));
    const size_t got = std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
    return got == out->size();
}

// 输入 x.vgm → x.wav（保留目录，只换扩展名）
std::string DefaultOut(const std::string& in) {
    const size_t dot = in.find_last_of('.');
    const size_t sep = in.find_last_of("/\\");
    if (dot == std::string::npos || (sep != std::string::npos && dot < sep))
        return in + ".wav";
    return in.substr(0, dot) + ".wav";
}

uint32_t ReadLE32(const std::vector<uint8_t>& d, size_t ofs) {
    if (ofs + 4 > d.size()) return 0;
    return static_cast<uint32_t>(d[ofs]) | (static_cast<uint32_t>(d[ofs + 1]) << 8) |
           (static_cast<uint32_t>(d[ofs + 2]) << 16) |
           (static_cast<uint32_t>(d[ofs + 3]) << 24);
}

void Usage() {
    std::printf(
        "vgm2wav —— 单芯片 VGM → WAV（ymfm 渲染；OPL 的 CSM 只有这一条路能出声）\n"
        "\n"
        "用法：\n"
        "  vgm2wav in.vgm [out.wav] [采样率]\n"
        "  vgm2wav --info in.vgm          只打印芯片/时长，不写文件\n"
        "\n"
        "支持芯片：\n"
        "  YM2151 (0x54)   8 通道 CSM，CSM 触发全部 8 通道\n"
        "  YM2203 (0x55)   只 ch3 的 CSM（CSM_TRIGGER_MASK = 1<<2）\n"
        "  YM3812 (0x5A)   9 通道 CSM  ← libvgm 系播放器会整段静音\n"
        "  YMF262 (0x5E/5F) 18 通道；**没有硬件 CSM**，靠软件逐通道重触发\n"
        "\n"
        "默认采样率 44100。VGM 的等待按 44100 计，内部从芯片原生率降采样。\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args = utf8::Args(argc, argv);
    if (args.size() <= 1) {
        Usage();
        return 2;
    }
    args.erase(args.begin());   // 丢掉 argv[0]
    bool info_only = false;
    std::vector<std::string> pos;
    for (const std::string& a : args) {
        if (a == "--info" || a == "-i") info_only = true;
        else if (a == "--help" || a == "-h") { Usage(); return 0; }
        else pos.push_back(a);
    }
    if (pos.empty()) {
        Usage();
        return 2;
    }

    const std::string in = pos[0];
    std::vector<uint8_t> blob;
    if (!ReadAll(in, &blob)) {
        std::fprintf(stderr, "error: cannot read %s\n", in.c_str());
        return 1;
    }
    if (blob.size() < 0x40 || std::memcmp(blob.data(), "Vgm ", 4) != 0) {
        std::fprintf(stderr, "error: %s is not a VGM file\n", in.c_str());
        return 1;
    }

    const std::string chip = speech::DetectVgmChip(blob);
    const uint32_t samples = ReadLE32(blob, 0x18);
    if (chip.empty()) {
        std::fprintf(stderr,
                     "error: %s 没有 YM2151 / YM2203 / YM3812 的时钟字段，不支持\n",
                     in.c_str());
        return 1;
    }
    std::printf("%s: %s, %u samples (%.2f s)\n", in.c_str(), chip.c_str(), samples,
                samples / 44100.0);
    if (info_only) return 0;

    int rate = 44100;
    if (pos.size() >= 3) {
        const int v = std::atoi(pos[2].c_str());
        if (v < 8000 || v > 192000) {
            std::fprintf(stderr, "error: 采样率 %d 不合理（8000..192000）\n", v);
            return 1;
        }
        rate = v;
    }
    const std::string out = (pos.size() >= 2) ? pos[1] : DefaultOut(in);

    std::string err;
    const std::vector<int16_t> pcm = speech::RenderVgmYmfm(blob, rate, &err);
    if (pcm.empty()) {
        std::fprintf(stderr, "error: render failed: %s\n", err.c_str());
        return 1;
    }
    if (!speech::WriteWav16Stereo(out, pcm, rate)) {
        std::fprintf(stderr, "error: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("wav = %s  (%zu frames, %.2f s, %d Hz)\n", out.c_str(), pcm.size() / 2,
                pcm.size() / 2.0 / rate, rate);
    return 0;
}
