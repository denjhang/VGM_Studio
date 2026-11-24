// YmfmRender.cpp —— ymfm 版 VGM → PCM。实现说明见 YmfmRender.h。
#include "YmfmRender.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ymfm_opl.h"
#include "ymfm_opm.h"
#include "ymfm_opn.h"

namespace speech {
namespace {

// 一个通用宿主：把 ymfm_set_timer 记下来，按主时钟周期递减。
class Host : public ymfm::ymfm_interface {
public:
    void ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) override {
        if (tnum >= 2) return;
        set_[tnum] = duration_in_clocks;
        cnt_[tnum] = duration_in_clocks;
    }
    void Advance(int64_t clocks) {
        for (uint32_t t = 0; t < 2; t++) {
            if (set_[t] <= 0) continue;   // <=0 表示未启动 / 已取消
            cnt_[t] -= clocks;
            while (cnt_[t] < 0) {
                cnt_[t] += set_[t];
                m_engine->engine_timer_expired(t);
            }
        }
    }
    void Reset() {
        set_[0] = set_[1] = -1;
        cnt_[0] = cnt_[1] = 0;
    }

private:
    int32_t set_[2] = {-1, -1};
    int64_t cnt_[2] = {0, 0};
};

// 所有芯片的统一调用面。
template <class Chip>
struct ChipDriver {
    Chip chip;
    int outputs = 1;
    explicit ChipDriver(Host& h) : chip(h) {}
    void Write(uint8_t reg, uint8_t val) {
        chip.write(0, reg);
        chip.write(1, val);
    }
    // 只有 YMF262 有 port 1；其余芯片不会走到这里（cmd2 默认 0xFF）。
    void WritePort(int, uint8_t reg, uint8_t val) { Write(reg, val); }
    // 前进一个芯片原生采样，返回各路输出
    template <class Out>
    void Generate(Out* o) {
        chip.generate(o, 1);
    }
    void Reset() { chip.reset(); }
};

// ★ YMF262 有**两个地址口**：port 0 = 寄存器 0x000..0x0FF，
//   port 1 = 0x100..0x1FF（bank 1 的 9 个通道全在 port 1）。
//   VGM 用 0x5E / 0x5F 两条命令区分，不能合并成一条。
template <>
struct ChipDriver<ymfm::ymf262> {
    ymfm::ymf262 chip;
    int outputs = 4;
    explicit ChipDriver(Host& h) : chip(h) {}
    void Write(uint8_t reg, uint8_t val) { WritePort(0, reg, val); }
    void WritePort(int port, uint8_t reg, uint8_t val) {
        chip.write(static_cast<uint32_t>(port) * 2, reg);
        chip.write(static_cast<uint32_t>(port) * 2 + 1, val);
    }
    template <class Out>
    void Generate(Out* o) {
        chip.generate(o, 1);
    }
    void Reset() { chip.reset(); }
};

int ReadLE32(const std::vector<uint8_t>& d, size_t ofs) {
    if (ofs + 4 > d.size()) return 0;
    return d[ofs] | (d[ofs + 1] << 8) | (d[ofs + 2] << 16) |
           (static_cast<int>(d[ofs + 3]) << 24);
}

// 每个芯片的时钟 → (原生采样率, 每次 generate 前进的主时钟数)
struct Timing {
    double native_rate;
    int64_t clocks_per_sample;
};

Timing OpnTiming(uint32_t clock) {
    // ym2203 默认 OPN_FIDELITY_MAX：sample_rate = clock/4，prescale = 6 → 前进 4 主时钟
    return {clock / 4.0, 4};
}

Timing OplTiming(uint32_t clock) {
    // OPL2：prescale 4 × OPERATORS 18 = 72；sample_rate = clock/72
    return {clock / 72.0, 72};
}

Timing Opl3Timing(uint32_t clock) {
    // OPL3：prescale 8 × OPERATORS 36 = 288；sample_rate = clock/288 ≈ 49.7 kHz
    // （正好是 OPL2 的 4 倍 —— YMF262 主时钟 14.3 MHz 是 YM3812 的 4 倍）
    return {clock / 288.0, 288};
}

Timing OpmTiming(uint32_t clock) {
    // OPM：DEFAULT_PRESCALE=2 × OPERATORS 32 = 64；sample_rate = clock/64 ≈ 55.9 kHz
    return {clock / 64.0, 64};
}

// 降采样：盒式平均。原生率 / 目标率可能不是整数（OPL2 49716/44100 = 1.1273），
// 用累加器做分数步进，每输出一个样本就把已经攒下的原生样本平均掉。
class Decimator {
public:
    Decimator(double native_rate, int out_rate)
        : step_(native_rate / out_rate), step_acc_(0.0) {}

    // 喂一个原生样本；攒够就吐一个输出样本
    bool Feed(double v, int16_t* out) {
        acc_ += v;
        n_ += 1;
        step_acc_ += 1.0;
        if (step_acc_ >= step_) {
            step_acc_ -= step_;
            *out = Clamp(acc_ / n_);
            acc_ = 0.0;
            n_ = 0;
            return true;
        }
        return false;
    }

private:
    static int16_t Clamp(double v) {
        // ymfm 的输出是整数域（OPL2 满幅约 ±32767，YM2203 约 ±16383），
        // 先限幅再取整；不缩放，宁可削顶也不要整体变小导致自检判"太轻"。
        v = std::max(-32768.0, std::min(32767.0, v));
        return static_cast<int16_t>(std::lround(v));
    }
    double step_;
    double step_acc_;
    double acc_ = 0.0;
    int n_ = 0;
};

// 各芯片的输出怎么折成单声道立体声：
//   YM2151 —— ymfm 给的是 2 路，由 0xC0 的 PAN 位决定哪些路有声。我们的语音
//             补丁全通道写 `0xC0+op = 0x00`（只走 out0），所以这里把两路**相加**
//             而不是取平均：相加在单侧有声时等于该侧原值（与 libvgm 的电平
//             一致，实测 −15.6→−9.6 dBFS），两侧都有声时才是真正的折叠。
//   YM2203 —— output[0]=FM、output[1]=SSG；语音只用 FM，取 [0]。
//   YM3812 —— 1 路。
template <class Chip>
struct Mixer {
    static double Sample(const typename Chip::output_data& o) { return o.data[0]; }
};
template <>
struct Mixer<ymfm::ym2151> {
    static double Sample(const ymfm::ym2151::output_data& o) {
        return static_cast<double>(o.data[0]) + static_cast<double>(o.data[1]);
    }
};
// YMF262 —— 4 路输出（NEW 模式下的 4 条混音总线，由 0xC0 的 bit4..7 选）。
// 我们的语音补丁把 18 个通道的 0xC0 全写成 0x11 ⇒ 只走 out0，所以取 data[0]。
// ★ 不能把 4 路相加：那是四条独立总线，相加只会把同一份信号放大。
template <>
struct Mixer<ymfm::ymf262> {
    static double Sample(const ymfm::ymf262::output_data& o) {
        return static_cast<double>(o.data[0]);
    }
};

template <class Chip>
std::vector<int16_t> RenderChip(const std::vector<uint8_t>& vgm, uint8_t cmd,
                                const char* chip_name, uint32_t clock, Timing timing,
                                int sample_rate, std::string* err, uint8_t cmd2 = 0xFF) {
    Host host;
    ChipDriver<Chip> drv(host);
    drv.Reset();

    const size_t dataofs = 0x34 + static_cast<size_t>(ReadLE32(vgm, 0x34));
    if (dataofs >= vgm.size()) {
        if (err) *err = "vgm data offset out of range";
        return {};
    }

    Decimator dec(timing.native_rate, sample_rate);
    std::vector<int16_t> pcm;
    const uint32_t total = ReadLE32(vgm, 0x18);
    if (total > 0) pcm.reserve(static_cast<size_t>(total) * 2);

    // 把一个 VGM 采样数的"等待"换算成芯片原生样本数
    auto emit_wait = [&](int64_t vgm_samples) {
        const int64_t n = static_cast<int64_t>(
            std::lround(static_cast<double>(vgm_samples) * timing.native_rate / 44100.0));
        for (int64_t i = 0; i < n; i++) {
            host.Advance(timing.clocks_per_sample);
            typename Chip::output_data o;
            drv.chip.generate(&o, 1);
            int16_t s = 0;
            if (dec.Feed(Mixer<Chip>::Sample(o), &s)) {
                pcm.push_back(s);
                pcm.push_back(s);
            }
        }
    };

    size_t p = dataofs;
    while (p < vgm.size()) {
        const uint8_t c = vgm[p];
        if (c == cmd) {
            if (p + 2 >= vgm.size()) break;
            drv.Write(vgm[p + 1], vgm[p + 2]);
            p += 3;
        } else if (c == cmd2) {
            // YMF262 的 port 1 写（0x5F）：寄存器地址在 0x100 段。
            if (p + 2 >= vgm.size()) break;
            drv.WritePort(1, vgm[p + 1], vgm[p + 2]);
            p += 3;
        } else if (c == 0x61) {
            if (p + 2 >= vgm.size()) break;
            emit_wait(vgm[p + 1] | (vgm[p + 2] << 8));
            p += 3;
        } else if (c >= 0x70 && c <= 0x7F) {
            emit_wait(c - 0x70 + 1);
            p += 1;
        } else if (c == 0x66) {
            break;
        } else if (c == 0x67) {
            // 数据块：0x67 0x66 tt ss ss ss ss + 数据。跳过。
            if (p + 6 >= vgm.size()) break;
            const uint32_t len = vgm[p + 3] | (vgm[p + 4] << 8) |
                                 (vgm[p + 5] << 16) | (static_cast<uint32_t>(vgm[p + 6]) << 24);
            p += 7 + len;
        } else {
            // 非本芯片的写命令：跳过（本模块只接受单芯片 VGM）
            if (err) {
                *err = std::string("vgm contains commands for other chips (only a single ") +
                       chip_name + " is supported)";
            }
            return {};
        }
    }
    return pcm;
}

}  // namespace

// 按头部时钟字段认芯片。VGM 用"时钟为 0 表示没有这颗芯片"，各芯片的字段互斥。
std::string DetectVgmChip(const std::vector<uint8_t>& vgm) {
    if (vgm.size() < 0x40 || std::memcmp(vgm.data(), "Vgm ", 4) != 0) return {};
    if (ReadLE32(vgm, 0x30)) return "YM2151";
    if (ReadLE32(vgm, 0x44)) return "YM2203";
    if (ReadLE32(vgm, 0x50)) return "YM3812";
    if (vgm.size() > 0x60 && ReadLE32(vgm, 0x5C)) return "YMF262";
    return {};
}

std::vector<int16_t> RenderVgmYmfm(const std::vector<uint8_t>& vgm, int sample_rate,
                                   std::string* err) {
    if (vgm.size() < 0x40 || std::memcmp(vgm.data(), "Vgm ", 4) != 0) {
        if (err) *err = "not a VGM file";
        return {};
    }
    const uint32_t opm_clock = static_cast<uint32_t>(ReadLE32(vgm, 0x30));
    const uint32_t opn_clock = static_cast<uint32_t>(ReadLE32(vgm, 0x44));
    const uint32_t opl_clock = static_cast<uint32_t>(ReadLE32(vgm, 0x50));
    const uint32_t opl3_clock =
        vgm.size() > 0x60 ? static_cast<uint32_t>(ReadLE32(vgm, 0x5C)) : 0;

    if (opm_clock) {
        std::printf("ymfm: YM2151 @ %u Hz\n", opm_clock);
        return RenderChip<ymfm::ym2151>(vgm, 0x54, "YM2151", opm_clock,
                                        OpmTiming(opm_clock), sample_rate, err);
    }
    if (opn_clock) {
        std::printf("ymfm: YM2203 @ %u Hz\n", opn_clock);
        return RenderChip<ymfm::ym2203>(vgm, 0x55, "YM2203", opn_clock,
                                        OpnTiming(opn_clock), sample_rate, err);
    }
    if (opl_clock) {
        std::printf("ymfm: YM3812 @ %u Hz\n", opl_clock);
        return RenderChip<ymfm::ym3812>(vgm, 0x5A, "YM3812", opl_clock,
                                        OplTiming(opl_clock), sample_rate, err);
    }
    if (opl3_clock) {
        std::printf("ymfm: YMF262 @ %u Hz\n", opl3_clock);
        return RenderChip<ymfm::ymf262>(vgm, 0x5E, "YMF262", opl3_clock,
                                        Opl3Timing(opl3_clock), sample_rate, err, 0x5F);
    }
    if (err) *err = "vgm has no YM2151 / YM2203 / YM3812 / YMF262 clock";
    return {};
}

}  // namespace speech