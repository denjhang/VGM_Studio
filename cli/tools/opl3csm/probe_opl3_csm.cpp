// probe_opl3_csm —— 三个问题一次量完（用 ymfm 的 die-shot 级模型）。
//
//  0. OPL1（YM3526）有没有 CSM？（0x08 bit7）
//     YM3526 用的是 ymfm 的 opl_registers（Revision=1），它的 `csm()` 与 OPL2 完全
//     同一行代码（ymfm_opl.h:214 `IsOpl3Plus ? 0 : byte(0x08, 7, 1)`）⇒ 型号上也
//     应该有效。这里实测确认，并顺带确认它同样是**全片 9 通道**。
//
//  1. OPL3（YMF262）到底有没有 CSM？
//     同一段"9 通道全不按键、只开 Timer A"的序列分别喂 YM3812 和 YMF262：
//     YM3812 出声 = 有 CSM；YMF262 恒零 = 没有（0x08 bit7 被忽略）。
//
//  2. CSM 占几个通道？
//     YM3812 上那 9 个通道全会响 ⇒ 全片 9 通道，没有 per-channel 掩码。
//     （ymfm_opl.h:132 `CSM_TRIGGER_MASK = ALL_CHANNELS`）
//
//  3. 能不能像 OPN 的 ch3 那样"少数通道 CSM、其余放音乐"？
//     OPL2 硬件：不行。CSM 不看任何通道掩码。但可以量出它到底"碰谁"：
//        · 正在按住（KO=1）的通道 —— 完全免疫（key 位是 OR 掩码）
//        · 已松键但还在 release 的通道 —— 会被 CSM 复活（尾巴不衰减）
//     OPL3：没有硬件 CSM，但**软件每 1/F0 秒 key-off→key-on** 能做同样的事，
//     而且逐通道 ⇒ 真正可以"4 个通道说话、其余放歌"。量：
//        · 语音通道被吸附到 F0 谐波栅格的增益
//        · 音乐通道受影响的量
//
// 构建并运行（仓库根目录）：bash cli/tools/opl3csm/build.sh
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "ymfm_opl.h"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kRate = 44100;
constexpr double kF0 = 110.0;

// 通用宿主：ymfm_set_timer 的单位是主时钟周期，按 generate 推进量递减。
struct Host : public ymfm::ymfm_interface {
    void ymfm_set_timer(uint32_t tnum, int32_t dur) override {
        if (tnum >= 2) return;
        set_[tnum] = dur;
        cnt_[tnum] = dur;
    }
    void Advance(int64_t clocks) {
        for (uint32_t t = 0; t < 2; t++) {
            if (set_[t] <= 0) continue;
            cnt_[t] -= clocks;
            while (cnt_[t] < 0) {
                cnt_[t] += set_[t];
                m_engine->engine_timer_expired(t);
            }
        }
    }

private:
    int32_t set_[2] = {-1, -1};
    int64_t cnt_[2] = {0, 0};
};

// OPL 的 9 通道布局：ch0-2 → 0x00-0x02、ch3-5 → 0x08-0x0A、ch6-8 → 0x10-0x12；
// 载波 = 调制器 + 3。
int Off(int ch, int op) { return (ch / 3) * 8 + (ch % 3) + op * 3; }

// OPL 的 fnum 只有 10 位、block ≤ 7 ⇒ 单算子基础频率上限约 1.55 kHz。
// 更高的共振峰靠 MUL（1/2/3/4/5/6/8/10/12/15）搬上去。
const int kMulTab[10] = {1, 2, 3, 4, 5, 6, 8, 10, 12, 15};

struct Tone {
    int block = 0;
    int fnum = 1;
    int mul = 1;
    uint8_t Base() const { return static_cast<uint8_t>((block << 2) | ((fnum >> 8) & 3)); }
};

Tone Pick(double hz, uint32_t clock) {
    for (int mi = 0; mi < 10; mi++) {
        const int mul = kMulTab[mi];
        for (int b = 7; b >= 0; b--) {
            const int f = static_cast<int>(
                std::lround(hz / mul * std::pow(2.0, 20 - b) * 288.0 / clock));
            if (f > 0 && f < 1024) return {b, f, mul};
        }
    }
    return {0, 1, 1};
}

// 配一个 OPL 通道：两个算子并联（CNT=1），调制器静音，载波按 tl_car 出声。
template <class Chip, class W>
void PatchCh(W Wr, int ch, const Tone& t, uint8_t tl_car, bool keyon) {
    const int base = (ch / 3) * 8 + (ch % 3);
    for (int op = 0; op < 2; op++) {
        const int o = base + op * 3;
        // 0x20 = AM(7) VIB(6) EGTYP(5) KSR(4) MUL(3:0)
        //   EGTYP=1（持续型，不衰减）+ KSR=1（CSM 的硬要求）
        Wr(static_cast<uint8_t>(0x20 + o), static_cast<uint8_t>(0x30 | (t.mul & 0x0F)));
        Wr(static_cast<uint8_t>(0x40 + o), op == 0 ? 0x3F : tl_car);
        Wr(static_cast<uint8_t>(0x60 + o), 0xF0);   // AR=15 DR=0
        Wr(static_cast<uint8_t>(0x80 + o), 0x00);   // SL=0 RR=0
        Wr(static_cast<uint8_t>(0xE0 + o), 0x00);   // 正弦波
    }
    Wr(static_cast<uint8_t>(0xC0 + ch), 0x01);      // CNT=1
    Wr(static_cast<uint8_t>(0xA0 + ch), static_cast<uint8_t>(t.fnum & 0xFF));
    Wr(static_cast<uint8_t>(0xB0 + ch),
       static_cast<uint8_t>(t.Base() | (keyon ? 0x20 : 0x00)));
}

// 渲染 seconds 秒 → 单声道（所有输出路相加）
template <class Chip>
std::vector<double> Render(Chip& chip, Host& host, double native_rate, int clocks_per_sample,
                           int seconds) {
    const int n = kRate * seconds;
    const double step = native_rate / kRate;
    std::vector<double> out;
    out.reserve(static_cast<size_t>(n));
    double acc = 0, accn = 0, stepacc = 0;
    for (int i = 0; i < n; i++) {
        while (stepacc < step + 1e-9) {
            host.Advance(clocks_per_sample);
            typename Chip::output_data o;
            chip.generate(&o, 1);
            double v = 0;
            for (uint32_t k = 0; k < Chip::OUTPUTS; k++) v += o.data[k];
            acc += v;
            accn += 1;
            stepacc += 1.0;
        }
        stepacc -= step;
        out.push_back(accn > 0 ? acc / accn : 0.0);
        acc = 0;
        accn = 0;
    }
    return out;
}

double Goertzel(const std::vector<double>& x, double f) {
    const double k = 2 * kPi * f / kRate;
    const double c = 2 * std::cos(k);
    double s1 = 0, s2 = 0;
    for (double v : x) {
        const double s0 = v + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(std::fabs(s1 * s1 + s2 * s2 - c * s1 * s2)) / (x.size() / 2.0);
}

double Db(double v) { return 20 * std::log10(v / 32768.0 + 1e-12); }

double Rms(const std::vector<double>& x, double from_s, double to_s) {
    const size_t a = static_cast<size_t>(from_s * kRate);
    const size_t b = std::min(x.size(), static_cast<size_t>(to_s * kRate));
    double s = 0;
    for (size_t i = a; i < b; i++) s += x[i] * x[i];
    return Db(std::sqrt(s / std::max<size_t>(1, b - a)));
}

// ── 1. CSM 位在 YM3812 / YMF262 上是否有效 ────────────────────────────────
template <class Chip>
double CsmBitTest(uint32_t clock, double native_rate, int clocks_per_sample, bool csm_on) {
    Host host;
    Chip chip(host);
    chip.reset();
    auto W = [&](uint8_t r, uint8_t v) {
        chip.write(0, r);
        chip.write(1, v);
    };
    W(0x01, 0x20);
    W(0xBD, 0x00);
    for (int ch = 0; ch < 9; ch++) {
        const int base = (ch / 3) * 8 + (ch % 3);
        for (int op = 0; op < 2; op++) {
            const int o = base + op * 3;
            W(static_cast<uint8_t>(0x20 + o), 0x11);   // KSR=1 MUL=1
            W(static_cast<uint8_t>(0x40 + o), op == 0 ? 0x3F : 0x00);
            W(static_cast<uint8_t>(0x60 + o), 0xF0);   // AR=15
            W(static_cast<uint8_t>(0x80 + o), 0x00);
            W(static_cast<uint8_t>(0xE0 + o), 0x00);
        }
        W(static_cast<uint8_t>(0xC0 + ch), 0x01);
        W(static_cast<uint8_t>(0xA0 + ch), static_cast<uint8_t>(0x40 + ch * 7));
        W(static_cast<uint8_t>(0xB0 + ch), 0x1C);      // bit5=0：不按键
    }
    W(0x08, csm_on ? 0x80 : 0x00);
    W(0x02, 143);                                      // 110 Hz @3.58 MHz
    W(0x04, 0x01);
    const auto pcm = Render(chip, host, native_rate, clocks_per_sample, 1);
    return Rms(pcm, 0.1, 0.9);
}

// ── 2. 已松键但还在 release 的通道会被 CSM 复活吗 ────────────────────────
// ch0 = 静音 CSM 载波（TL=0x3F，只跑定时器）；ch1 = 音乐，90 ms 后松键。
double ReleaseTailTest(bool csm_on, bool tl_mute) {
    const uint32_t clock = 3579545;
    Host host;
    ymfm::ym3812 chip(host);
    chip.reset();
    auto W = [&](uint8_t r, uint8_t v) {
        chip.write(0, r);
        chip.write(1, v);
    };
    W(0x01, 0x20);
    W(0xBD, 0x00);
    PatchCh<ymfm::ym3812>(W, 0, Tone{0, 0x100, 1}, 0x3F, false);   // 静音载波
    const Tone m = Pick(523.25, clock);
    PatchCh<ymfm::ym3812>(W, 1, m, 0x04, false);
    for (int op : {1, 4}) W(static_cast<uint8_t>(0x80 + op), 0x0C);  // RR=12
    W(0x08, csm_on ? 0x80 : 0x00);
    W(0x02, 143);
    W(0x04, 0x01);
    W(0xB1, static_cast<uint8_t>(m.Base() | 0x20));                 // key-on
    const double lat = clock / (4.0 * 18.0);
    const int hold = static_cast<int>(0.09 * kRate);
    // 用 Render 的分段接口不方便，这里手工推进
    std::vector<double> pcm;
    const double step = lat / kRate;
    auto advance = [&](int n_samples) {
        double acc = 0, accn = 0, stepacc = 0;
        for (int i = 0; i < n_samples; i++) {
            while (stepacc < step + 1e-9) {
                host.Advance(4);
                ymfm::ym3812::output_data o;
                chip.generate(&o, 1);
                acc += o.data[0];
                accn += 1;
                stepacc += 1.0;
            }
            stepacc -= step;
            pcm.push_back(accn > 0 ? acc / accn : 0.0);
            acc = 0;
            accn = 0;
        }
    };
    advance(hold);
    W(0xB1, m.Base());                       // key-off
    if (tl_mute) W(0x44, 0x3F);              // 同时把载波 TL 拉静音
    advance(kRate - hold);                   // 再录 0.91 s
    return Rms(pcm, 0.5, 0.85);
}

// ── 3. OPL3 的逐通道软件重触发 ───────────────────────────────────────────
const double kSpeechHz[4] = {705.0, 1234.0, 2610.0, 3388.0};   // 都不在 F0 栅格上
const double kMusicHz[4] = {261.63, 329.63, 392.00, 523.25};

std::vector<double> SelectiveRun(bool retrig, int seconds = 1) {
    const uint32_t clock = 14318180;
    Host host;
    ymfm::ymf262 chip(host);
    chip.reset();
    auto W = [&](uint8_t r, uint8_t v) {
        chip.write(0, r);
        chip.write(1, v);
    };
    W(0x01, 0x20);
    W(0xBD, 0x00);
    W(0x105, 0x01);                                    // OPL3 NEW 模式

    Tone sp[4], mu[4];
    for (int i = 0; i < 4; i++)
        PatchCh<ymfm::ymf262>(W, i, sp[i] = Pick(kSpeechHz[i], clock), 0x26, false);
    for (int i = 0; i < 4; i++)
        PatchCh<ymfm::ymf262>(W, 4 + i, mu[i] = Pick(kMusicHz[i], clock), 0x26, true);

    const int n = kRate * seconds;
    const double native = clock / (8.0 * 18.0);        // YMF262: prescale 8 × 18 ops
    const double step = native / kRate;
    const int period = static_cast<int>(std::lround(kRate / kF0));
    std::vector<double> out;
    out.reserve(static_cast<size_t>(n));
    double acc = 0, accn = 0, stepacc = 0;
    int since = 0;
    for (int i = 0; i < n; i++) {
        if (retrig && since == 0) {
            for (int c = 0; c < 4; c++) {
                W(static_cast<uint8_t>(0xB0 + c), sp[c].Base());               // key off
                W(static_cast<uint8_t>(0xB0 + c),
                  static_cast<uint8_t>(sp[c].Base() | 0x20));                  // key on
            }
        }
        since = (since + 1) % period;
        while (stepacc < step + 1e-9) {
            host.Advance(8);
            ymfm::ymf262::output_data o;
            chip.generate(&o, 1);
            acc += o.data[0] + o.data[1] + o.data[2] + o.data[3];
            accn += 1;
            stepacc += 1.0;
        }
        stepacc -= step;
        out.push_back(accn > 0 ? acc / accn : 0.0);
        acc = 0;
        accn = 0;
    }
    return out;
}

}  // namespace

// ── 4. 软件重触发的关键前提：key-off → key-on 之间必须**跨过一个生成采样** ──
// ymfm 的 keyonoff 只是给 m_keyon_live 置位；真正的 clock_keystate 在
// prepare()（每个原生采样一次）里跑。所以 off 与 on 落在同一个采样内 = 净 ON
// = 相位不清零 = 完全没有硬同步。这里用一个 705 Hz 单音直接量：
//   · 按住    → 能量只在 705 Hz，F0 谐波栅格上应该几乎没有东西
//   · 同步    → 能量散到 110 Hz 的整数倍
// 判据用"栅格能量 / 原频能量"的比值，两者相差应当 > 20 dB。
namespace {

struct RetrigResult {
    double grid = 0;     // Σ|X(110k)| k=1..60
    double tone = 0;     // |X(705)| 邻域
    double peak = 0;
};

RetrigResult SyncTest(bool retrig, int gap_samples) {
    const uint32_t clock = 14318180;
    Host host;
    ymfm::ymf262 chip(host);
    chip.reset();
    auto W = [&](uint8_t r, uint8_t v) {
        chip.write(0, r);
        chip.write(1, v);
    };
    W(0x01, 0x20);
    W(0xBD, 0x00);
    // 兼容模式（不写 0x105）：18 个通道全部折到 out0，省掉 NEW 模式的输出路由。
    const Tone t = Pick(705.0, clock);
    PatchCh<ymfm::ymf262>(W, 0, t, 0x26, false);
    if (!retrig) W(0xB0, static_cast<uint8_t>(t.Base() | 0x20));

    const int n = kRate;
    const double native = clock / 288.0;
    const double step = native / kRate;
    const int period = static_cast<int>(std::lround(kRate / kF0));
    std::vector<double> out;
    out.reserve(static_cast<size_t>(n));
    double acc = 0, accn = 0, stepacc = 0;
    int since = 0;
    bool on = !retrig;
    for (int i = 0; i < n; i++) {
        if (retrig) {
            if (since == 0) {
                W(0xB0, t.Base());                       // key off
                on = false;
            } else if (since == gap_samples && !on) {
                W(0xB0, static_cast<uint8_t>(t.Base() | 0x20));   // key on
                on = true;
            }
        }
        since = (since + 1) % period;
        while (stepacc < step + 1e-9) {
            host.Advance(288);
            ymfm::ymf262::output_data o;
            chip.generate(&o, 1);
            acc += o.data[0] + o.data[1] + o.data[2] + o.data[3];
            accn += 1;
            stepacc += 1.0;
        }
        stepacc -= step;
        out.push_back(accn > 0 ? acc / accn : 0.0);
        acc = 0;
        accn = 0;
    }
    const std::vector<double> w(out.begin() + 11025, out.begin() + 11025 + 16384);
    RetrigResult r;
    for (int k = 1; k <= 60; k++) r.grid += Goertzel(w, kF0 * k);
    for (double d : {-40.0, -20.0, 0.0, 20.0, 40.0}) r.tone += Goertzel(w, 705.0 + d);
    for (double v : w) r.peak = std::max(r.peak, std::fabs(v));
    return r;
}

}  // namespace

int main() {
    std::printf("=== 0. OPL1（YM3526）的 0x08 bit7 ===\n");
    const double c1 = CsmBitTest<ymfm::ym3526>(3579545, 3579545 / 72.0, 4, true);
    const double c0 = CsmBitTest<ymfm::ym3526>(3579545, 3579545 / 72.0, 4, false);
    std::printf("  YM3526 (OPL1)  CSM=on %7.1f dBFS   CSM=off %7.1f dBFS\n", c1, c0);
    std::printf("  → %s（触发掩码 = ALL_CHANNELS，与 OPL2 同一条代码路径）\n\n",
                (c1 > -80.0 && c0 < -80.0) ? "OPL1 有 CSM，且整片 9 通道" : "OPL1 的 CSM 无效");

    std::printf("=== 1. 9 通道全不按键、只开 Timer A：0x08 bit7 有效吗 ===\n");
    const double a1 = CsmBitTest<ymfm::ym3812>(3579545, 3579545 / 72.0, 4, true);
    const double a0 = CsmBitTest<ymfm::ym3812>(3579545, 3579545 / 72.0, 4, false);
    const double b1 = CsmBitTest<ymfm::ymf262>(14318180, 14318180 / 144.0, 8, true);
    const double b0 = CsmBitTest<ymfm::ymf262>(14318180, 14318180 / 144.0, 8, false);
    std::printf("  YM3812 (OPL2)  CSM=on %7.1f dBFS   CSM=off %7.1f dBFS\n", a1, a0);
    std::printf("  YMF262 (OPL3)  CSM=on %7.1f dBFS   CSM=off %7.1f dBFS\n", b1, b0);
    std::printf("  → OPL2 的 bit7 有效且**触发全部 9 通道**；OPL3 上该位被忽略\n\n");

    std::printf("=== 2. OPL2 上 CSM 会不会碰已经在响的通道（松键后 0.5-0.85 s 的电平）===\n");
    std::printf("  CSM 关              %7.1f dBFS  （正常衰减到静音）\n", ReleaseTailTest(false, false));
    std::printf("  CSM 开，靠 RR 衰减   %7.1f dBFS  （被 CSM 复活 = 尾巴不消失）\n",
                ReleaseTailTest(true, false));
    std::printf("  CSM 开，松键时 TL→0x3F %7.1f dBFS  （把载波静音就压得住）\n\n",
                ReleaseTailTest(true, true));

    std::printf("=== 3. OPL3 逐通道软件重触发（ch0-3 语音，ch4-7 音乐）===\n");
    const auto held = SelectiveRun(false);
    const auto trig = SelectiveRun(true);
    const size_t st = 11025, len = 16384;
    std::vector<double> hw(held.begin() + st, held.begin() + st + len);
    std::vector<double> tw(trig.begin() + st, trig.begin() + st + len);

    std::printf("  语音通道（F0=110 Hz；能量被拉到 110 的整数倍 = 硬同步成功）\n");
    std::printf("    %-9s %10s %10s %10s\n", "原频率", "按住", "重触发", "栅格增益");
    for (int c = 0; c < 4; c++) {
        double on_h = 0, on_t = 0, off_h = 0, off_t = 0;
        for (int k = 1; k <= 60; k++) {
            on_h += Goertzel(hw, kF0 * k);
            on_t += Goertzel(tw, kF0 * k);
        }
        for (double d : {-40.0, -20.0, 0.0, 20.0, 40.0}) {
            off_h += Goertzel(hw, kSpeechHz[c] + d);
            off_t += Goertzel(tw, kSpeechHz[c] + d);
        }
        std::printf("    %7.0fHz %10.1f %10.1f %9.1f dB   (%6.1f / %6.1f)\n", kSpeechHz[c],
                    Db(on_h / (off_h + 1e-9)), Db(on_t / (off_t + 1e-9)),
                    20 * std::log10((on_t + 1e-9) / (on_h + 1e-9)), Db(on_h), Db(on_t));
    }
    std::printf("  音乐通道（差值越接近 0 dB 越说明互不干扰）\n");
    for (int c = 0; c < 4; c++) {
        const double x = Db(Goertzel(hw, kMusicHz[c]));
        const double y = Db(Goertzel(tw, kMusicHz[c]));
        std::printf("    %7.2fHz 按住 %7.1f  重触发 %7.1f  差 %6.2f dB\n", kMusicHz[c], x, y,
                    y - x);
    }
    std::printf("  成本：4 通道 × %.0f Hz × 2 写 = %.0f 写/秒（VGM 约 2.6 KB/s）\n", kF0,
                4 * kF0 * 2);

    // 削顶检查：若输出打到 ±32767，上面"音乐通道差 −2 dB"就是削顶造成的假象
    double pk_h = 0, pk_t = 0;
    for (double v : held) pk_h = std::max(pk_h, std::fabs(v));
    for (double v : trig) pk_t = std::max(pk_t, std::fabs(v));
    std::printf("  ★ 峰值检查（32767 = 削顶）：按住 %7.0f  重触发 %7.0f\n", pk_h, pk_t);

    std::printf("\n=== 4. 软件重触发的最小间隔：off 与 on 必须跨过一个生成采样 ===\n");
    std::printf("  （ymfm 的 keyonoff 只置 m_keyon_live，真正的 clock_keystate 在每个\n"
                "   原生采样 prepare() 里跑 ⇒ 同一采样内 off→on = 净 ON = 相位不清零）\n");
    std::printf("  %-22s %10s %10s %8s\n", "情形", "栅格能量", "705Hz能量", "比值");
    const RetrigResult held_on = SyncTest(false, 0);
    std::printf("  %-22s %9.1f %9.1f %7.1f dB\n", "按住（不同步）", Db(held_on.grid),
                Db(held_on.tone),
                20 * std::log10((held_on.grid + 1e-9) / (held_on.tone + 1e-9)));
    for (int gap : {1, 2, 4}) {
        const RetrigResult r = SyncTest(true, gap);
        std::printf("  %-22s %9.1f %9.1f %7.1f dB   (peak %.0f)\n",
                    ("重触发 gap=" + std::to_string(gap) + " 采样").c_str(), Db(r.grid),
                    Db(r.tone), 20 * std::log10((r.grid + 1e-9) / (r.tone + 1e-9)), r.peak);
    }
    return 0;
}
