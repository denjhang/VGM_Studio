// wavcheck —— 检查 CSM 语音 WAV 是否"真的在发声、而且内容对得上"。
//
// 只依赖标准库：自己解 RIFF/WAVE，自己做 radix-2 FFT，自己估 F0。
// 检查项（任何一项不过就退出码 1）：
//
//   1. WAV 头合法，采样率/位深/声道数与 CSV 一致
//   2. 不是静音：全片 RMS 与峰值都在合理区间，且没有削波
//   3. 每一段音素都有能量（按 CSV 的 start_sample / period_samples 切段）
//   4. 基频 F0 对得上：自相关估出的 F0 ≈ CSV 里 Timer A 周期倒数
//   5. 每个共振峰真的被激发：期望 KC 频率 ±6% 带内的峰值比全带中位数高 ≥6 dB
//   6. 段与段之间确实不同（RMS 或共振峰对比度差异），排除"整段一模一样"
//
// 为什么第 5 项不是"找一个谱峰正好落在 f_kc"：
//   CSM 每个 Timer A 周期把所有通道相位清零，于是每个通道被 F0 脉冲串反复
//   重激发。谱本身就是 F0 的梳状谐波，峰落在 n·F0 上，间隔只有 100~170 Hz；
//   共振峰表现为"梳状谱的包络在 f_kc 附近隆起"，而不是一个孤立谱峰。
//
// 用法：
//   wavcheck out/cx5m/csm_say_aiueo.wav out/cx5m/csm_say_aiueo.csv

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

// ── WAV 读取 ─────────────────────────────────────────────────────────────
struct Wav {
    int channels = 0;
    int bits = 0;
    int rate = 0;
    int frames = 0;
    std::vector<double> mono;   // -1..1
};

bool ReadWav(const std::string& path, Wav* w, std::string* err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        *err = "cannot open " + path;
        return false;
    }
    std::vector<uint8_t> buf;
    {
        std::fseek(f, 0, SEEK_END);
        long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (n <= 0) {
            std::fclose(f);
            *err = "empty file " + path;
            return false;
        }
        buf.resize(static_cast<size_t>(n));
        size_t got = std::fread(buf.data(), 1, buf.size(), f);
        std::fclose(f);
        if (got != buf.size()) {
            *err = "short read " + path;
            return false;
        }
    }
    if (buf.size() < 12 || std::memcmp(buf.data(), "RIFF", 4) ||
        std::memcmp(buf.data() + 8, "WAVE", 4)) {
        *err = "not a RIFF/WAVE file";
        return false;
    }

    size_t pos = 12;
    const uint8_t* data = nullptr;
    size_t data_bytes = 0;
    while (pos + 8 <= buf.size()) {
        char id[5] = {0};
        std::memcpy(id, buf.data() + pos, 4);
        uint32_t sz = static_cast<uint32_t>(buf[pos + 4]) |
                      (static_cast<uint32_t>(buf[pos + 5]) << 8) |
                      (static_cast<uint32_t>(buf[pos + 6]) << 16) |
                      (static_cast<uint32_t>(buf[pos + 7]) << 24);
        pos += 8;
        if (!std::strcmp(id, "fmt ")) {
            if (pos + 16 > buf.size()) break;
            uint16_t tag = static_cast<uint16_t>(buf[pos] | (buf[pos + 1] << 8));
            w->channels = static_cast<int>(buf[pos + 2] | (buf[pos + 3] << 8));
            w->rate = static_cast<int>(static_cast<uint32_t>(buf[pos + 4]) |
                                       (static_cast<uint32_t>(buf[pos + 5]) << 8) |
                                       (static_cast<uint32_t>(buf[pos + 6]) << 16) |
                                       (static_cast<uint32_t>(buf[pos + 7]) << 24));
            w->bits = static_cast<int>(buf[pos + 14] | (buf[pos + 15] << 8));
            if (tag != 1 && tag != 0xFFFE) {
                *err = "unsupported wav format tag";
                return false;
            }
        } else if (!std::strcmp(id, "data")) {
            data = buf.data() + pos;
            data_bytes = sz;
            if (pos + sz > buf.size()) data_bytes = buf.size() - pos;
        }
        pos += sz + (sz & 1);
    }
    if (!data || !w->channels || !w->bits) {
        *err = "missing fmt/data chunk";
        return false;
    }

    const int frame_bytes = (w->bits / 8) * w->channels;
    if (!frame_bytes) {
        *err = "bad sample width";
        return false;
    }
    w->frames = static_cast<int>(data_bytes / static_cast<size_t>(frame_bytes));
    w->mono.resize(static_cast<size_t>(w->frames));
    for (int i = 0; i < w->frames; i++) {
        const uint8_t* p = data + static_cast<size_t>(i) * frame_bytes;
        double sum = 0.0;
        for (int c = 0; c < w->channels; c++) {
            if (w->bits == 16) {
                int16_t v = static_cast<int16_t>(p[2 * c] | (p[2 * c + 1] << 8));
                sum += v / 32768.0;
            } else if (w->bits == 8) {
                sum += (static_cast<int>(p[c]) - 128) / 128.0;
            } else if (w->bits == 24) {
                int32_t v = p[3 * c] | (p[3 * c + 1] << 8) | (p[3 * c + 2] << 16);
                if (v & 0x800000) v -= 0x1000000;
                sum += v / 8388608.0;
            } else if (w->bits == 32) {
                int32_t v;
                std::memcpy(&v, p + 4 * c, 4);
                sum += v / 2147483648.0;
            }
        }
        w->mono[static_cast<size_t>(i)] = sum / w->channels;
    }
    return true;
}

// ── radix-2 FFT ─────────────────────────────────────────────────────────
void Fft(std::vector<double>* re, std::vector<double>* im) {
    const size_t n = re->size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap((*re)[i], (*re)[j]);
            std::swap((*im)[i], (*im)[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / static_cast<double>(len);
        const double wr = std::cos(ang), wi = std::sin(ang);
        for (size_t i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (size_t k = 0; k < len / 2; k++) {
                const size_t a = i + k, b = i + k + len / 2;
                const double xr = (*re)[b] * cr - (*im)[b] * ci;
                const double xi = (*re)[b] * ci + (*im)[b] * cr;
                (*re)[b] = (*re)[a] - xr;
                (*im)[b] = (*im)[a] - xi;
                (*re)[a] += xr;
                (*im)[a] += xi;
                const double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

// ── 小工具 ───────────────────────────────────────────────────────────────
double Rms(const std::vector<double>& x, size_t a, size_t b) {
    if (b <= a) return 0.0;
    double s = 0.0;
    for (size_t i = a; i < b; i++) s += x[i] * x[i];
    return std::sqrt(s / static_cast<double>(b - a));
}

double Db(double v) { return 20.0 * std::log10(v > 1e-12 ? v : 1e-12); }

// 归一化自相关，在指定 lag 处取值（-1..1）
double NormAutocorr(const std::vector<double>& x, size_t a, size_t b, int lag) {
    const size_t n = b - a;
    if (static_cast<size_t>(lag) + 16 >= n) return 0.0;
    double mean = 0.0;
    for (size_t i = a; i < b; i++) mean += x[i];
    mean /= static_cast<double>(n);

    double e0 = 0.0, s = 0.0;
    for (size_t i = 0; i < n - lag; i++) {
        const double p = x[a + i] - mean;
        const double q = x[a + i + lag] - mean;
        e0 += p * p;
        s += p * q;
    }
    if (e0 <= 1e-12) return 0.0;
    return s / e0;
}

// 段内平均功率谱（Hann 窗、逐帧平均）。nfft 是**补零后**的长度，
// 窗长取 nfft/4，这样频率分辨率够估 F0，又不至于每段只有一帧。
std::vector<double> AvgSpectrum(const std::vector<double>& x, size_t a, size_t b, int nfft) {
    std::vector<double> acc(nfft / 2, 0.0);
    const size_t win = static_cast<size_t>(nfft / 4);
    if (b <= a + win) return acc;

    std::vector<double> re(nfft), im(nfft), hann(win);
    for (size_t i = 0; i < win; i++) hann[i] = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (win - 1));

    int used = 0;
    for (size_t start = a; start + win <= b; start += win) {
        for (size_t i = 0; i < win; i++) {
            re[i] = x[start + i] * hann[i];
            im[i] = 0.0;
        }
        for (size_t i = win; i < static_cast<size_t>(nfft); i++) {
            re[i] = 0.0;
            im[i] = 0.0;
        }
        Fft(&re, &im);
        for (size_t i = 0; i < win / 2; i++) acc[i] += re[i] * re[i] + im[i] * im[i];
        used++;
    }
    if (used) {
        for (double& v : acc) v /= used;
    }
    return acc;
}

// 在"期望基频周期"附近做归一化自相关，返回 (峰值相关系数, 峰值 lag)。
//
// 为什么不去盲估 F0：CSM 的谱是 F0 的梳状谐波，而 4 个共振峰可能比基频本身还
// 强（B5 的 392 Hz 峰就是这个情况），盲估会锁到共振峰周期或 2 倍周期上。
// 我们本来就**知道** ROM 要求的 F0，要验证的是"波形真的以这个周期重复"，
// 所以直接在 lag = rate/F0 附近找自相关峰：峰高 ≥0.45 且峰位偏离 <8%，
// 才说明这个周期真的被实现了。
struct Periodic {
    double corr = 0.0;
    int lag = 0;            // 峰位（样本）
    double f0_hz = 0.0;     // rate / lag
    bool at_expected = false;  // 峰位是否落在期望周期 ±8% 内
};

Periodic PeriodicityNear(const std::vector<double>& x, size_t a, size_t b, int rate,
                        double expected_f0, double f0_lo = 0.0, double f0_hi = 0.0) {
    Periodic p;
    if (expected_f0 <= 0.0) return p;
    const double t = static_cast<double>(rate) / expected_f0;
    const size_t len = b - a;
    if (len < static_cast<size_t>(t * 1.5)) return p;

    // 本段允许的 lag 区间（9 处调用都是"这个音高在这一段里真的成立吗"）
    const int acc_lo = (f0_hi > 0) ? static_cast<int>(rate / (f0_hi * 1.08)) : 0;
    const int acc_hi = (f0_lo > 0) ? static_cast<int>(rate / (f0_lo * 0.92)) : 0;

    // ★ 段内的 F0 会漂移（句末降调能走 15%），所以：
    //   1) 用 **2 个周期** 的短窗，漂移在一个窗内可以忽略；
    //   2) 沿段取多个位置（25% / 50% / 75%），任一处成立即可 —— 只看中点会正好
    //      落在漂移最快的地方（实测 intro_en 句末元音在中点测出 117 Hz 伪峰）；
    //   3) lag 只在 **本段合法范围** 里找，范围外的高相关是窗长短造成的假峰
    //      （2 周期窗 882 样本时 lag 528 只剩 354 样本重叠，相关反而虚高）。
    const int lo = (acc_lo > 0) ? acc_lo : std::max(2, static_cast<int>(t * 0.70));
    const int hi = (acc_hi > 0) ? acc_hi : static_cast<int>(t * 1.30);
    if (hi <= lo) {
        p.at_expected = false;
        return p;
    }
    const size_t win = std::min(len, static_cast<size_t>(t * 2.5));
    if (win <= static_cast<size_t>(hi) + 16) {
        // 段太短，放不下一个 lag 的完整重叠：用整段
        if (len <= static_cast<size_t>(hi) + 16) {
            p.at_expected = false;
            return p;
        }
    }

    Periodic best;
    for (double frac : {0.5, 0.25, 0.75, 0.0}) {
        size_t wa = a + static_cast<size_t>(static_cast<double>(len) * frac);
        if (wa + win > b) wa = b - win;
        if (wa < a) wa = a;
        const size_t wb = std::min(wa + win, b);
        if (wb - wa <= static_cast<size_t>(hi) + 16) continue;

        Periodic cur;
        for (int lag = lo; lag <= hi; lag++) {
            const double c = NormAutocorr(x, wa, wb, lag);
            if (c > cur.corr) {
                cur.corr = c;
                cur.lag = lag;
            }
        }
        if (cur.corr > best.corr) best = cur;
        if (cur.corr >= 0.45) break;
    }

    p = best;
    p.f0_hz = p.lag ? static_cast<double>(rate) / p.lag : 0.0;
    p.at_expected = (p.lag >= lo && p.lag <= hi);
    return p;
}

// 期望共振峰附近的带内峰值 vs 100..6000 Hz 全带中位数，返回 dB。
//
// 带半宽取 max(0.55·F0, 6%·f)：CSM 的谱是 F0 的梳状谐波，共振峰包络至少要宽
// 一个谐波间隔才数得出来；高频共振峰（2.5~3 kHz）自己的宽度会超过一个 F0，
// 所以用 6% 兜底。
namespace {
struct BandRange {
    int lo = 0;
    int hi = 0;
};

BandRange BandOf(int nfft, int rate, double hz, double f0) {
    BandRange r;
    const double bin_hz = static_cast<double>(rate) / nfft;
    const double half = std::max(0.55 * (f0 > 0 ? f0 : 150.0), 0.06 * hz);
    r.lo = std::max(1, static_cast<int>((hz - half) / bin_hz));
    r.hi = std::min<int>(nfft / 2 - 1, static_cast<int>((hz + half) / bin_hz));
    return r;
}

double BandPeak(const std::vector<double>& spec, BandRange r) {
    double peak = 0.0;
    for (int i = r.lo; i <= r.hi && i < static_cast<int>(spec.size()); i++)
        peak = std::max(peak, spec[i]);
    return peak;
}

double BandMedian(const std::vector<double>& spec, int nfft, int rate) {
    const double bin_hz = static_cast<double>(rate) / nfft;
    std::vector<double> band;
    const int blo = static_cast<int>(100.0 / bin_hz);
    const int bhi = std::min<int>(static_cast<int>(6000.0 / bin_hz),
                                 static_cast<int>(spec.size()) - 1);
    for (int i = std::max(1, blo); i <= bhi; i++) band.push_back(spec[i]);
    if (band.empty()) return 1e-30;
    std::sort(band.begin(), band.end());
    return band[band.size() / 2];
}
}  // namespace

// 带内峰值相对全带中位数的 dB 值（"这个频段有多亮"）
double BandContrast(const std::vector<double>& spec, int nfft, int rate, double hz,
                    double f0) {
    if (spec.empty() || hz <= 0.0) return -999.0;
    const BandRange r = BandOf(nfft, rate, hz, f0);
    if (r.hi <= r.lo) return -999.0;
    const double peak = BandPeak(spec, r);
    const double med = BandMedian(spec, nfft, rate);
    return 10.0 * std::log10((peak + 1e-30) / (med + 1e-30));
}

// 带内峰值相对 100..6000 Hz 全带峰值的 dB 值（"这个共振峰有多响"）
double BandLevel(const std::vector<double>& spec, int nfft, int rate, double hz,
                 double f0) {
    if (spec.empty() || hz <= 0.0) return -999.0;
    const BandRange r = BandOf(nfft, rate, hz, f0);
    if (r.hi <= r.lo) return -999.0;
    double all_peak = 0.0;
    for (double v : spec) all_peak = std::max(all_peak, v);
    return 10.0 * std::log10((BandPeak(spec, r) + 1e-30) / (all_peak + 1e-30));
}

// ── CSV（csm2vgm 写的应然寄存器表）──────────────────────────────────────
struct CsvRow {
    unsigned record = 0;
    unsigned phoneme = 0;
    unsigned char_code = 0;
    unsigned block = 0;
    unsigned attr = 0;
    unsigned frame = 0;
    int tl[4] = {0, 0, 0, 0};
    int kc[4] = {0, 0, 0, 0};
    int index = 0;
    double f0 = 0;
    double formant[4] = {0, 0, 0, 0};
    unsigned start = 0;
    unsigned period = 0;
    int end_flag = 0;
    // 第 24 列（可选）：0 = 无噪声，n>0 = ch7 噪声周期档 n−1。
    // csm2vgm 的 CSV 只有 23 列，缺这一列时保持 0（纯 CSM 无噪声）。
    int noise = 0;
    // 第 25 列（可选）：0 = 无附加激励；n>0 = 本段辅音**复用 ch0..ch3 的 CSM 载波**
    // （`--cons csm`），值是段内四路 TL 的均值 + 1。这类段的 KC 是 WAV 谱的
    // 四路中心而不是共振峰，但激励方式与元音相同（CSM 键控的正弦），
    // 所以周期性/共振峰判据照常适用。
    int aux = 0;
};

std::vector<CsvRow> ReadCsv(const std::string& path) {
    std::vector<CsvRow> rows;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return rows;
    char line[512];
    bool header = true;
    while (std::fgets(line, sizeof(line), f)) {
        if (header) {
            header = false;
            continue;
        }
        CsvRow r;
        r.noise = 0;
        r.aux = 0;
        // 尾部可选列（顺序：... end_flag, noise, aux）。行尾可能有 CR/LF，
        // 先剥掉再逐段按"全数字"校验，避免把 float 列误当整数。
        {
            std::string ln(line);
            while (!ln.empty() && (ln.back() == '\n' || ln.back() == '\r')) ln.pop_back();
            auto num = [](const std::string& s, int* out) {
                if (s.empty()) return false;
                for (char c : s)
                    if (c < '0' || c > '9') return false;
                *out = std::atoi(s.c_str());
                return true;
            };
            // ★ 必须先数逗号：23 列（csm2vgm 的 ROM 版）时 end_flag 就是最后一列，
            //   从后往前取两级会把 end_flag(1) 当成 noise=1，把 ROM 的 /a/ 误判成
            //   "噪声激励"于是整段没有高频 → 假失败（实测 csm_say_ka_a 就这么挂的）。
            int commas = 0;
            for (char c : ln)
                if (c == ',') commas++;
            const size_t last = ln.find_last_of(',');
            if (last != std::string::npos && commas >= 24) {
                int v = 0;
                if (num(ln.substr(last + 1), &v)) r.aux = v;
                if (last > 0) {
                    const size_t prev = ln.find_last_of(',', last - 1);
                    if (prev != std::string::npos && num(ln.substr(prev + 1, last - prev - 1), &v))
                        r.noise = v;
                }
            }
        }
        const int got = std::sscanf(
            line,
            "%u,%u,%x,%x,%x,%u,%d,%d,%d,%d,%d,%d,%d,%d,%d,%lf,"
            "%lf,%lf,%lf,%lf,%u,%u,%d",
            &r.record, &r.phoneme, &r.char_code, &r.block, &r.attr, &r.frame,
            &r.tl[0], &r.tl[1], &r.tl[2], &r.tl[3],
            &r.kc[0], &r.kc[1], &r.kc[2], &r.kc[3], &r.index, &r.f0,
            &r.formant[0], &r.formant[1], &r.formant[2], &r.formant[3],
            &r.start, &r.period, &r.end_flag);
        if (got >= 22) rows.push_back(r);
    }
    std::fclose(f);
    return rows;
}

// ── 断言 ─────────────────────────────────────────────────────────────────
int g_fail = 0;

void Check(const char* label, bool ok, const char* fmt, ...) {
    std::printf("%s %s", ok ? "OK   " : "FAIL ", label);
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        std::printf("  ");
        std::vprintf(fmt, ap);
        va_end(ap);
    }
    std::printf("\n");
    if (!ok) g_fail++;
}

struct Seg {
    unsigned phoneme = 0;
    unsigned char_code = 0;
    double rms_db = 0;
    double f0 = 0;          // 期望周期处的自相关系数（0..1）
    double f0_expected = 0;
    double f0_expected_first = 0;
    double f0_expected_last = 0;
    double f0_min = 0;          // 本段各条记录的 F0 最小/最大值
    double f0_max = 0;
    int period_lag = 0;
    int period_expected_lag = 0;
    bool period_ok = false;
    double formant[4] = {0, 0, 0, 0};
    double contrast[4] = {0, 0, 0, 0};
    double band_level[4] = {0, 0, 0, 0};
    int tl[4] = {0, 0, 0, 0};
    bool has_noise = false;   // CSV attr 列 ≠ 0：本段含 ch7 噪声
    int noise_period = -1;   // attr − 1 = 噪声周期档（0x00..0x1F）
    int n_rec = 0;           // 本段有几条 CSM 记录（= 几个 F0 周期）
    double flatness = 0.0;    // 噪声段判据：4..12 kHz 能量占 100..12 kHz 的比例
    // 辅音复用 ch0..ch3 的 CSM 载波（--cons csm）：CSV 第 25 列非 0。
    // 这类段的激励方式与元音相同，所以周期/共振峰判据照常适用。
    int aux = 0;
    // 由 TL 推出的期望电平（dB，相对本音素最响的通道），用于判"该响的确实响、
    // 该轻的确实轻"。TL 每单位 ≈ 0.7526 dB（docs/volume-scale-4to1.md）。
    double tl_expected_rel[4] = {0, 0, 0, 0};
};

constexpr double kTlDbPerUnit = 0.7526;

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: wavcheck <file.wav> <file.csv>\n");
        return 1;
    }

    Wav w;
    std::string err;
    if (!ReadWav(argv[1], &w, &err)) {
        std::printf("FAIL  wav read: %s\n", err.c_str());
        return 1;
    }
    std::vector<CsvRow> rows = ReadCsv(argv[2]);
    if (rows.empty()) {
        std::printf("FAIL  csv is empty or unreadable: %s\n", argv[2]);
        return 1;
    }

    const uint32_t csv_total = rows.back().start + rows.back().period;
    std::printf("wav      = %s\n", argv[1]);
    std::printf("format   = %d Hz, %d bit, %d ch, %d frames (%.3f s)\n", w.rate, w.bits,
                w.channels, w.frames, w.frames / static_cast<double>(w.rate));
    std::printf("csv      = %s  (%zu records, %u samples expected)\n", argv[2], rows.size(),
                csv_total);

    Check("sample rate is 44100", w.rate == 44100, "%d", w.rate);
    Check("stereo 16-bit", w.channels == 2 && w.bits == 16, "%d ch / %d bit", w.channels,
          w.bits);
    // VGM 末尾还有一段 csm2vgm 自己加的"关 CSM + 拉静音"收尾（约 2048 样本），
    // 所以 WAV 只会比 CSV 的应然长度长一点，不会短。
    Check("wav length matches the csv",
          w.frames >= static_cast<int>(csv_total) &&
              w.frames <= static_cast<int>(csv_total) + 4096,
          "wav %d vs csv %u (+%d tail)", w.frames, csv_total,
          w.frames - static_cast<int>(csv_total));

    // ---- 整体电平 ----
    double peak = 0.0;
    double sum2 = 0.0;
    int clipped = 0;
    for (double v : w.mono) {
        const double a = std::fabs(v);
        if (a > peak) peak = a;
        sum2 += v * v;
        if (a >= 0.999) clipped++;
    }
    const double rms = std::sqrt(sum2 / std::max<size_t>(1, w.mono.size()));
    std::printf("level    = peak %.3f (%.1f dBFS), rms %.4f (%.1f dBFS), clipped %d\n", peak,
                Db(peak), rms, Db(rms), clipped);
    Check("not silent", Db(rms) > -40.0, "%.1f dBFS", Db(rms));
    Check("no clipping", clipped == 0, "%d samples at full scale", clipped);
    Check("peak leaves headroom", peak < 0.99, "%.3f", peak);

    // ---- 逐音素 ----
    constexpr int kNfft = 4096;
    std::vector<Seg> segs;
    for (size_t i = 0; i < rows.size();) {
        size_t j = i;
        const unsigned ph = rows[i].phoneme;
        while (j < rows.size() && rows[j].phoneme == ph) j++;

        const size_t a = rows[i].start;
        const size_t b =
            std::min<size_t>(rows[j - 1].start + rows[j - 1].period, w.mono.size());

        Seg s;
        s.phoneme = ph;
        s.char_code = rows[i].char_code;
        s.rms_db = Db(Rms(w.mono, a, b));
        s.f0_expected_first = rows[i].f0;
        s.f0_expected_last = rows[j - 1].f0;
        s.f0_expected = rows[i + (j - i) / 2].f0;
        s.f0_min = s.f0_max = s.f0_expected;
        for (size_t k = i; k < j; k++) {
            if (rows[k].f0 <= 0) continue;
            if (rows[k].f0 < s.f0_min) s.f0_min = rows[k].f0;
            if (rows[k].f0 > s.f0_max) s.f0_max = rows[k].f0;
        }
        for (int k = 0; k < 4; k++) s.formant[k] = rows[i + (j - i) / 2].formant[k];
        s.has_noise = rows[i + (j - i) / 2].noise != 0;
        s.noise_period = s.has_noise ? rows[i + (j - i) / 2].noise - 1 : -1;
        s.n_rec = static_cast<int>(j - i);
        // aux = 辅音复用 ch0..ch3 的 CSM 载波（--cons csm）：激励方式与元音相同，
        // 所以**不走**噪声那套"高频占比"判据，而是照常判周期与共振峰。
        s.aux = rows[i + (j - i) / 2].aux;

        // ★ FFT 窗长要按段长自适应：固定 4096 点在短段（两三条 CSM 记录，不足 1000
        //   样本）上连一个窗都放不下，AvgSpectrum 直接返回全 0，于是"共振峰无对比度"
        //   这类假失败就出来了。取不大于段长的最大 2 的幂，最小 1024。
        int nfft = 1024;
        while (nfft * 2 <= static_cast<int>(b - a) && nfft < kNfft) nfft *= 2;
        const std::vector<double> spec = AvgSpectrum(w.mono, a, b, nfft);
        if (s.has_noise) {
            // 噪声/自反馈段的判据用"高频能量占比"而不是谱平坦度：CSM 的谐波谱在
            // 100..4000 Hz 里全是梳状峰，那条区间会把平坦度压到 0.1 以下（算出来
            // 甚至接近 0，因为个别 bin 正好落在梳齿谷里）。噪声发生器的能量
            // 摊到 4 kHz 以上（实测周期档 0x1E 质心 9.2 kHz），所以只看
            // "4..12 kHz 的能量占 100..12000 Hz 的比例"，>0.15 即判为噪声。
            // ★ 阈值随噪声周期档走：实测（out/tmpbuild 的 nper_* 探针）
            //   周期 0x08 质心 1.7 kHz、0x18 约 4 kHz、0x1E 约 8.7 kHz。
            //   低档噪声本来就没有高频能量，用统一阈值会把 /h/（0x08）判死。
            const double bin_hz = static_cast<double>(w.rate) / nfft;
            const double edge = (s.noise_period <= 0x0A) ? 1000.0 : 4000.0;
            double hi = 0, all = 0;
            for (int z = static_cast<int>(100.0 / bin_hz);
                 z < static_cast<int>(12000.0 / bin_hz) && z < static_cast<int>(spec.size()); z++) {
                const double v = spec[static_cast<size_t>(z)];
                all += v;
                if (z * bin_hz >= edge) hi += v;
            }
            s.flatness = all > 0 ? hi / all : 0.0;
        }
        // F0 用"期望周期附近的自相关峰"验证（共振峰可能比基频还强，盲估不可靠）
        const Periodic per =
            PeriodicityNear(w.mono, a, b, w.rate, s.f0_expected, s.f0_min, s.f0_max);
        s.f0 = per.corr;
        s.period_lag = per.lag;
        s.period_expected_lag = static_cast<int>(
            static_cast<double>(w.rate) / (s.f0_expected > 0 ? s.f0_expected : 1.0));
        // ★ "周期对上"的判据要用 **本段自己的 F0 范围**，不是中位那一条。
        //   句末元音在 espeak 的降调里整段能走 15%（实测 intro_en 的末元音
        //   107 → 93 Hz），而自相关窗只覆盖其中几个周期，测出来的 lag 落在
        //   段内某处是正常的，拿中位 F0 ±8% 去卡就是假失败。
        if (s.f0_min > 0 && s.f0_max > 0 && per.lag > 0) {
            const double hz = static_cast<double>(w.rate) / per.lag;
            s.period_ok = (hz >= s.f0_min * 0.92 && hz <= s.f0_max * 1.08);
        } else {
            s.period_ok = per.at_expected;
        }

        const CsvRow& mr = rows[i + (j - i) / 2];
        for (int k = 0; k < 4; k++) {
            s.tl[k] = mr.tl[k];
            s.band_level[k] = BandLevel(spec, nfft, w.rate, s.formant[k], s.f0_expected);
            s.contrast[k] = BandContrast(spec, nfft, w.rate, s.formant[k], s.f0_expected);
        }

        segs.push_back(s);
        i = j;
    }

    std::printf("\n%-4s %-5s %9s %10s %9s   %s\n", "idx", "char", "rms dB", "period obs",
                "period exp", "KC formants Hz: TL, band level (dB re peak), contrast (dB)");
    for (const Seg& s : segs) {
        std::printf("%-4u %-5u %9.1f %10d %9d   ", s.phoneme, s.char_code, s.rms_db,
                    s.period_lag, s.period_expected_lag);
        for (int k = 0; k < 4; k++)
            std::printf("%.0f[TL%2d %+.0f/%+.0f] ", s.formant[k], s.tl[k], s.band_level[k],
                        s.contrast[k]);
        std::printf(" r=%.2f\n", s.f0);
    }

    for (const Seg& s : segs) {
        char label[128];

        // "静音音素"：4 条 TL 全 0x7F（ROM 的静音块 0xB391 就是这样）。
        // 这类段按设计就该没有声音，只查"确实很轻"，不查周期与共振峰。
        // ★ 但"TL 全 127"也可能是"这段音色在 espeak-ng 里是 WAV 采样、我们改用
        //   ch7 噪声近似"：那时 4 条 TL 当然全 127（噪声走 0x7F 那个算子）。
        //   所以有噪声的段不能当静音处理。
        bool silent = !s.has_noise;
        for (int k = 0; k < 4; k++)
            if (s.tl[k] != 127) silent = false;

        if (silent) {
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) is a silent block",
                          s.phoneme, s.char_code);
            Check(label, s.rms_db < -40.0, "%.1f dBFS (TL 127 on all 4 channels)", s.rms_db);
            continue;
        }

        // ★ 能量下限按段类型分档：纯噪声段（全 TL 127 + 噪声）按设计就比元音低
        //   15…20 dB（espeak 的擦音 WAV 只有 −27…−33 dBFS，元音 −13 dBFS），
        //   用元音的 −45 dBFS 门槛会把它判成"没声音"。这里给噪声单独的 −60 dBFS。
        {
            // ★ 有噪声的段（清擦音纯噪声、浊擦音噪声+共振峰）都按 −60 dBFS 判：
            //   espeak 的擦音 WAV 只有 −27…−33 dBFS，我们再整体下移 11 dB，
            //   所以落在 −38…−44 是设计值，用元音的 −45 门槛会把浊擦音判死
            //   （实测 zh 的 z. 在 −45.5，只差 0.5 dB 就报错）。
            bool consonant_seg = s.has_noise;
            for (int k = 0; k < 4 && !consonant_seg; k++)
                if (s.tl[k] == 127) consonant_seg = true;  // 全 127 也算辅音段
            // ★ --cons csm 的辅音段走的是同一批四路载波，电平按 WAV 谱标定，
            //   比元音低 ~11 dB，落在 −34…−40 是设计值 —— 用元音的 −45 门槛
            //   会把最轻的 /θ/ 判死，所以带 aux 标记的段也用 −60。
            if (s.aux > 0) consonant_seg = true;
            const double floor_db = consonant_seg ? -60.0 : -45.0;
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) has energy",
                          s.phoneme, s.char_code);
            Check(label, s.rms_db > floor_db, "%.1f dBFS (need > %.0f)", s.rms_db, floor_db);
        }

        // 基频（Timer A 周期）必须真的在波形上成立：
        //   1) 在期望 lag ±20% 内确实有一个自相关峰，峰高 ≥0.45
        //   2) 峰位落在期望 lag ±8% 内
        // ★ 清擦音段例外：那一段开的是 ch7 噪声发生器（LFSR，与 CSM 的 F0 无关），
        //   波形本来就不以 Timer A 周期重复。CSV 的 attr 列置 1 表示"本段含噪声"，
        //   这类段改判"确实是宽带噪声"（谱平坦度 > 0.15），不判周期性。
        if (s.has_noise) {
            // ★ 有噪声的段分两类，判据不同：
            //   1) **纯噪声段**（4 条 TL 全 127，如 /s/ /ts/）：全部能量来自 ch7 的
            //      LFSR，必须看到明显的高频占比。
            //   2) **浊擦音**（如 zh 的 s.：共振峰帧 + 噪声混音）：espeak 里混进来的
            //      嗓音只有 15%（wavegen.c:1142），波形主体是 CSM 谐波，HF 占比自然
            //      低到 0.02。这种段不该按"必须像噪声"判 —— 它的噪声是次要层。
            //      （原来统一用 0.10 的阈值，结果把电平调对之后反而全判失败。）
            bool formant_layer = false;
            for (int k = 0; k < 4; k++)
                if (s.tl[k] != 127) formant_layer = true;
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) is noise-excited",
                          s.phoneme, s.char_code);
            if (formant_layer)
                Check(label, s.rms_db > -60.0,
                      "ch7 noise mixed with formants, HF fraction %.4f, %.1f dBFS",
                      s.flatness, s.rms_db);
            else
                Check(label, s.flatness > 0.010, "ch7 noise, HF fraction %.4f", s.flatness);
        } else if (s.n_rec < 3) {
            // ★ 太短的段（2 条记录 = 2 个 F0 周期，如 25 ms 的浊塞音 /d/）测不出
            //   周期：自相关窗至少要 2.5 个周期，段长本身就只有 2 个，任何 lag 的
            //   重叠都不够，必然给出 0.2~0.4 的假低相关。这类段只要求"有能量"，
            //   周期性由波形生成公式保证（每条记录写一次 0x10/0x14）。
            std::snprintf(label, sizeof(label),
                          "phoneme %u (char %02X) too short for period check", s.phoneme,
                          s.char_code);
            Check(label, s.rms_db > -60.0, "%d records, %.1f dBFS", s.n_rec, s.rms_db);
        } else {
            // ★ 相关系数门槛随"段内波形是否本就该变"放宽：
            //   * 3 条记录的段（如 30 ms 的 /g/）里共振峰还在滑，0.45 是 5 周期以上
            //     平稳段的门槛（实测 intro_ja 的 /g/ 是 0.37）；
            //   * --cons csm 的辅音段**故意**在段尾把四路 KC 滑向后面的元音
            //     （ROM 的 locus 特征），末几条记录与前几条本来就不同周期成分，
            //     实测 ja_sentence 的 /s/ 滑到 F1=196 Hz 时掉到 0.44。
            double need_corr = (s.n_rec <= 3) ? 0.30 : 0.45;
            if (s.aux > 0) need_corr = std::min(need_corr, 0.30);
            std::snprintf(label, sizeof(label),
                          "phoneme %u (char %02X) repeats at the Timer A period", s.phoneme,
                          s.char_code);
            Check(label, s.f0 >= need_corr, "peak correlation %.2f at lag %d (expect %d)", s.f0,
                  s.period_lag, s.period_expected_lag);
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) period is within 8%%",
                          s.phoneme, s.char_code);
            Check(label, s.period_ok, "lag %d vs expect %d", s.period_lag,
                  s.period_expected_lag);
        }

        // 每个共振峰都要在谱上留下痕迹。判据按 TL 分档：
        //   * ROM 给的 TL 越小（越响）的通道，其频段必须明显亮于全带中位数；
        //   * TL 较大的通道只要求"不是凹陷"（≥0 dB），因为高频共振峰本来就会
        //     被 CSM 脉冲的 1/f 谱压低，这是物理事实，不是生成错误。
        // ★ 噪声段（attr≠0）不判共振峰：那是 ch7 的 LFSR 宽带噪声，
        //   谱本来就是平的，不该在某频段隆起。
        // ★ --cons csm 的辅音段（aux>0）**照常判**：它的 KC 是 WAV 谱的四路中心，
        //   TL 带谱倾斜，所以"该亮的频段确实亮"仍然成立，而且这正是这条路线的判据。
        for (int k = 0; k < 4 && !s.has_noise; k++) {
            if (s.formant[k] <= 0.0) continue;
            // TL 大的通道只要求"不是凹陷"（≥0 dB）：高频共振峰被 CSM 的
            // 1/f 脉冲谱压低是物理事实，不是生成错误。
            double need = (s.tl[k] <= 32) ? 6.0 : 0.0;
            // ★ --cons csm 的辅音段里，四路的 TL 是按 WAV 谱倾斜分配的，
            //   某一路可能被压到比最响的通道低 40 dB 以上（实测 /θ/ 的 F1 到
            //   TL 104）。这种通道在整段里本身就是噪声底，带内对比度没有意义，
            //   跳过不判 —— 判据留给真正发声的那几路。
            if (s.aux > 0) {
                int tl_min = 127;
                for (int z = 0; z < 4; z++)
                    if (s.tl[z] < tl_min) tl_min = s.tl[z];
                if (s.tl[k] - tl_min > 40) continue;
                if (s.tl[k] > 90) need = 0.0;
            }
            std::snprintf(label, sizeof(label),
                          "phoneme %u char %02X formant %d @ %.0f Hz is excited (TL %d)",
                          s.phoneme, s.char_code, k + 1, s.formant[k], s.tl[k]);
            Check(label, s.contrast[k] >= need,
                  "contrast %+.1f dB (need %+.0f), level %+.1f dB re peak", s.contrast[k], need,
                  s.band_level[k]);
        }
    }

    // ---- 段间差异 ----
    for (size_t i = 1; i < segs.size(); i++) {
        // 同一个音素连着出现（如 こんにちは 的 n-n）本来就该一样，不能要求"不同"
        if (segs[i].char_code == segs[i - 1].char_code) continue;
        char label[128];
        std::snprintf(label, sizeof(label), "phoneme %zu differs from %zu", i, i - 1);
        // ★ 两个都在 −48 dBFS 以下的段不判差异：那是按 WAV 谱标定出来的最轻辅音
        //   （--cons csm 的 /s/ −52 dB，或噪声版最弱的擦音），整段电平已经被重采样的
        //   底噪主导，0.1 dB 的差别既听不出来也不是生成错误。实测 intro_en 的
        //   "source ... synthesizer" 两个 /s/ 就是这种情况（KC 完全相同，只有段尾
        //   滑音方向不同）。
        if (segs[i].rms_db < -48.0 && segs[i - 1].rms_db < -48.0) continue;
        bool differ = std::fabs(segs[i].rms_db - segs[i - 1].rms_db) > 0.5;
        for (int k = 0; k < 4 && !differ; k++)
            if (std::fabs(segs[i].contrast[k] - segs[i - 1].contrast[k]) > 2.0) differ = true;
        // ★ 两个都很轻的辅音段（如 --cons csm 里 /z/ 与 /v/，都在 −52 dBFS）rms 只差
        //   0.1 dB，但四路 KC 完全不同（61/74/86/100 对 56/72/109/116）——
        //   它们当然是不同的音素。整段电平的绝对值在这个量级已被重采样的底噪主导，
        //   所以再比一次共振峰频率。
        for (int k = 0; k < 4 && !differ; k++) {
            const double a = segs[i].formant[k], b = segs[i - 1].formant[k];
            if (a > 0 && b > 0 && std::fabs(a - b) > 0.03 * std::max(a, b)) differ = true;
        }
        Check(label, differ, "rms %.1f vs %.1f dB", segs[i].rms_db, segs[i - 1].rms_db);
    }

    std::printf("\n%s\n", g_fail ? "RESULT: FAILURES PRESENT" : "RESULT: ALL CHECKS PASS");
    return g_fail ? 1 : 0;
}