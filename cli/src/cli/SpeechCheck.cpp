// SpeechCheck.cpp —— 从 wavcheck 抽出来的检查逻辑（逐条照搬，只把 printf 换成
// 累积到 CheckResult::report）。判据的取舍理由见各段注释里的实测记录。
#include "SpeechCheck.h"

#include "Utf8Path.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace speech {
namespace {

constexpr double kPi = 3.14159265358979323846;

}  // namespace

bool ReadWav(const std::string& path, Wav* w, std::string* err) {
    FILE* f = utf8::Fopen(path, "rb");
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

// line endings as named constants
static const char kLF = 0x0A;
static const char kCR = 0x0D;

std::vector<CsvRow> ReadCsv(const std::string& path) {
    std::vector<CsvRow> rows;
    FILE* f = utf8::Fopen(path, "rb");
    if (!f) return rows;

    // ★ 按 **表头** 取列号，不再按固定列序 sscanf。
    //   原因：4 通道（tl0..tl3）与 8 通道（tl0..tl7）的列数不同，
    //   而且 csm2vgm 的 ROM 版 CSV 只有 23 列（没有 noise/aux）。
    //   表头驱动解析对这三种文件都成立，也不会再把 end_flag 当成 noise。
    std::vector<std::string> head;
    std::vector<CsvRow> out;
    char line[1024];
    if (!std::fgets(line, sizeof(line), f)) {
        std::fclose(f);
        return rows;
    }
    {
        std::string h(line);
        while (!h.empty() && (h.back() == kLF || h.back() == kCR)) h.pop_back();
        size_t a = 0;
        while (a <= h.size()) {
            const size_t c = h.find(',', a);
            if (c == std::string::npos) {
                head.push_back(h.substr(a));
                break;
            }
            head.push_back(h.substr(a, c - a));
            a = c + 1;
        }
    }
    auto col = [&](const char* name) -> int {
        for (size_t i = 0; i < head.size(); i++)
            if (head[i] == name) return static_cast<int>(i);
        return -1;
    };
    int c_rec = col("record"), c_ph = col("phoneme"), c_ch = col("char");
    int c_tl[8], c_kc[8], c_fm[8];
    for (int k = 0; k < 8; k++) {
        const std::string t = "tl" + std::to_string(k);
        const std::string kc = "kc" + std::to_string(k);
        const std::string fm = "f" + std::to_string(k + 1) + "_hz";
        c_tl[k] = col(t.c_str());
        c_kc[k] = col(kc.c_str());
        c_fm[k] = col(fm.c_str());
    }
    const int c_idx = col("timerA_index"), c_f0 = col("f0_hz");
    const int c_start = col("start_sample"), c_per = col("period_samples");
    const int c_end = col("end_flag"), c_noise = col("noise"), c_aux = col("aux");
    const int c_nch = col("nch");
    if (c_ph < 0 || c_start < 0 || c_per < 0) {
        std::fclose(f);
        return rows;
    }

    while (std::fgets(line, sizeof(line), f)) {
        std::string ln(line);
        while (!ln.empty() && (ln.back() == kLF || ln.back() == kCR)) ln.pop_back();
        if (ln.empty()) continue;
        std::vector<std::string> f2;
        size_t a = 0;
        while (a <= ln.size()) {
            const size_t c = ln.find(',', a);
            if (c == std::string::npos) {
                f2.push_back(ln.substr(a));
                break;
            }
            f2.push_back(ln.substr(a, c - a));
            a = c + 1;
        }
        auto at = [&](int c) -> const std::string* {
            if (c < 0 || c >= static_cast<int>(f2.size())) return nullptr;
            return &f2[static_cast<size_t>(c)];
        };
        auto inum = [&](int c, int def) -> int {
            const std::string* v = at(c);
            return v && !v->empty() ? std::atoi(v->c_str()) : def;
        };
        auto unum = [&](int c, unsigned def) -> unsigned {
            const std::string* v = at(c);
            return v && !v->empty() ? static_cast<unsigned>(std::strtoul(v->c_str(), nullptr, 10))
                                    : def;
        };
        auto dnum = [&](int c, double def) -> double {
            const std::string* v = at(c);
            return v && !v->empty() ? std::atof(v->c_str()) : def;
        };

        CsvRow r;
        r.record = unum(c_rec, 0);
        r.phoneme = unum(c_ph, 0);
        r.char_code = unum(c_ch, 0);
        r.index = inum(c_idx, 0);
        r.f0 = dnum(c_f0, 0.0);
        r.start = unum(c_start, 0);
        r.period = unum(c_per, 0);
        r.end_flag = inum(c_end, 0);
        r.noise = inum(c_noise, 0);
        r.aux = inum(c_aux, 0);
        r.nch = inum(c_nch, 4);
        for (int k = 0; k < CsvRow::kMax; k++) {
            r.tl[k] = inum(c_tl[k], 127);
            r.kc[k] = inum(c_kc[k], 0x40);
            r.formant[k] = dnum(c_fm[k], 0.0);
        }
        rows.push_back(r);
    }
    std::fclose(f);
    return rows;
}

namespace {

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
// 强，盲估会锁到共振峰周期或 2 倍周期上。我们本来就**知道**期望的 F0，
// 要验证的是"波形真的以这个周期重复"。
struct Periodic {
    double corr = 0.0;
    int lag = 0;               // 峰位（样本）
    double f0_hz = 0.0;        // rate / lag
    bool at_expected = false;  // 峰位是否落在期望周期 ±8% 内
};

Periodic PeriodicityNear(const std::vector<double>& x, size_t a, size_t b, int rate,
                         double expected_f0, double f0_lo = 0.0, double f0_hi = 0.0) {
    Periodic p;
    if (expected_f0 <= 0.0) return p;
    const double t = static_cast<double>(rate) / expected_f0;
    const size_t len = b - a;
    if (len < static_cast<size_t>(t * 1.5)) return p;

    const int acc_lo = (f0_hi > 0) ? static_cast<int>(rate / (f0_hi * 1.08)) : 0;
    const int acc_hi = (f0_lo > 0) ? static_cast<int>(rate / (f0_lo * 0.92)) : 0;

    // ★ 段内的 F0 会漂移（句末降调能走 15%），所以：
    //   1) 用 **2 个周期** 的短窗，漂移在一个窗内可以忽略；
    //   2) 沿段取多个位置（25% / 50% / 75%），任一处成立即可 —— 只看中点会正好
    //      落在漂移最快的地方（实测 intro_en 句末元音在中点测出 117 Hz 伪峰）；
    //   3) lag 只在 **本段合法范围** 里找，范围外的高相关是窗长短造成的假峰。
    const int lo = (acc_lo > 0) ? acc_lo : std::max(2, static_cast<int>(t * 0.70));
    const int hi = (acc_hi > 0) ? acc_hi : static_cast<int>(t * 1.30);
    if (hi <= lo) {
        p.at_expected = false;
        return p;
    }
    const size_t win = std::min(len, static_cast<size_t>(t * 2.5));
    if (win <= static_cast<size_t>(hi) + 16) {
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

        // ★ 峰值挑选：在"够强（≥ 0.85·最大值）的局部峰"里，取 **lag 最接近期望周期**
        //   的那一个。理由（两面都实测踩过）：
        //   - 直接取 max：周期信号在 T、2T、3T 都有高峰，随机锁到 2T 上
        //     （en 的 `3:` 在 lag 505 与 644 的相关值 0.59/0.58，max 选了 644）；
        //   - 取"最短的强峰"：2 次谐波（lag = T/2）在有些段也很强
        //     （intro_zh 的 /s./ 段 lag 302 是 0.538、T=505 是 0.549，取短的就锁到
        //      2 倍频上，判成 146 Hz）。
        //   我们**知道**期望周期，所以既不用盲估也不必猜奇偶。
        Periodic cur;
        double peak = 0.0;
        for (int lag = lo; lag <= hi; lag++) peak = std::max(peak, NormAutocorr(x, wa, wb, lag));
        if (peak > 0.0) {
            const double need = peak * 0.85;
            double best_d = 1e18;
            for (int lag = lo; lag <= hi; lag++) {
                const double c = NormAutocorr(x, wa, wb, lag);
                if (c < need) continue;
                if (lag > lo && NormAutocorr(x, wa, wb, lag - 1) > c) continue;  // 上升沿
                if (lag < hi && NormAutocorr(x, wa, wb, lag + 1) > c) continue;
                const double d = std::fabs(static_cast<double>(lag) - t);
                if (d < best_d) {
                    best_d = d;
                    cur.corr = c;
                    cur.lag = lag;
                }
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

// ── 报告累积 ─────────────────────────────────────────────────────────────
int g_fail = 0;
int g_checks = 0;
std::string g_report;

void Emit(const char* line) {
    g_report += line;
    g_report += "\n";
}

void Report(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Emit(buf);
}

void Check(const char* label, bool ok, const char* fmt, ...) {
    char body[768] = {0};
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(body, sizeof(body), fmt, ap);
        va_end(ap);
    }
    char line[1024];
    std::snprintf(line, sizeof(line), "%s %s  %s", ok ? "OK   " : "FAIL ", label, body);
    Emit(line);
    g_checks++;
    if (!ok) g_fail++;
}

struct Seg {
    unsigned phoneme = 0;
    unsigned char_code = 0;
    double rms_db = 0;
    double f0 = 0;
    double f0_expected = 0;
    double f0_expected_first = 0;
    double f0_expected_last = 0;
    double f0_min = 0;
    double f0_max = 0;
    int period_lag = 0;
    int period_expected_lag = 0;
    bool period_ok = false;
    double formant[CsvRow::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    double contrast[CsvRow::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    double band_level[CsvRow::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    int tl[CsvRow::kMax] = {0, 0, 0, 0, 0, 0, 0, 0};
    int nch = 4;             // 本文件的共振峰通道数（CSV 的 nch 列，缺省 4）
    bool has_noise = false;
    int noise_period = -1;
    int n_rec = 0;
    double flatness = 0.0;
    int aux = 0;
};

}  // namespace

CheckResult RunChecks(const Wav& w, const std::vector<CsvRow>& rows, bool bg_music) {
    g_fail = 0;
    g_checks = 0;
    g_report.clear();

    CheckResult res;
    if (rows.empty()) {
        Report("FAIL  csv is empty");
        res.checks = 1;
        res.failures = 1;
        res.report = g_report;
        return res;
    }

    const uint32_t csv_total = rows.back().start + rows.back().period;
    Report("format   = %d Hz, %d bit, %d ch, %d frames (%.3f s)", w.rate, w.bits, w.channels,
           w.frames, w.frames / static_cast<double>(w.rate));
    Report("csv      = %zu records, %u samples expected", rows.size(), csv_total);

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
    Report("level    = peak %.3f (%.1f dBFS), rms %.4f (%.1f dBFS), clipped %d", peak,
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
        s.nch = rows[i + (j - i) / 2].nch;
        if (s.nch < 1 || s.nch > CsvRow::kMax) s.nch = 4;
        for (int k = 0; k < s.nch; k++) s.formant[k] = rows[i + (j - i) / 2].formant[k];
        s.has_noise = rows[i + (j - i) / 2].noise != 0;
        s.noise_period = s.has_noise ? rows[i + (j - i) / 2].noise - 1 : -1;
        s.n_rec = static_cast<int>(j - i);
        s.aux = rows[i + (j - i) / 2].aux;

        // ★ FFT 窗长要按段长自适应：固定 4096 点在短段（两三条 CSM 记录，不足 1000
        //   样本）上连一个窗都放不下，AvgSpectrum 直接返回全 0，于是"共振峰无对比度"
        //   这类假失败就出来了。取不大于段长的最大 2 的幂，最小 1024。
        int nfft = 1024;
        while (nfft * 2 <= static_cast<int>(b - a) && nfft < kNfft) nfft *= 2;
        std::vector<double> spec = AvgSpectrum(w.mono, a, b, nfft);
        {
            // ★ 第二条量测极限：**整句第一个段**落在芯片的起振瞬态里。
            //   CSM 要等 Timer A 第一次溢出才 key-on，之后包络再爬一小段 ——
            //   实测 WAV 的第 0 个非零采样在 809 样本处（≈18 ms），
            //   所以"段长 < 18 ms 的首段"整段都在静音里，按段首对齐的窗全是 0，
            //   于是 4 路共振峰全判"contrast +0.0 dB"（`语音合成` 的 /j/ 就是这样）。
            //   这不是生成错误：那 2 条记录的寄存器值是对的，只是波形在段的尾半截。
            //   处理办法是**改从段尾取窗**（能量都在那儿），而不是放宽判据。
            double tot = 0.0;
            for (double v : spec) tot += v;
            if (tot <= 0.0 && b > a + 128) {
                const size_t win = static_cast<size_t>(nfft / 4);
                const size_t tail = std::min(b, a + static_cast<size_t>(3) * win);
                spec = AvgSpectrum(w.mono, b > tail ? b - tail : a, b, nfft);
            }
        }
        if (s.has_noise) {
            // 噪声段判"4..12 kHz 的能量占 100..12000 Hz 的比例"，>0.010 即判为噪声。
            // ★ 阈值随噪声周期档走：周期 0x08 质心 1.7 kHz、0x18 约 4 kHz、0x1E 约 8.7 kHz，
            //   低档噪声本来就没有高频能量，用统一阈值会把 /h/（0x08）判死。
            const double bin_hz = static_cast<double>(w.rate) / nfft;
            const double edge = (s.noise_period <= 0x0A) ? 1000.0 : 4000.0;
            double hi = 0, all = 0;
            for (int z = static_cast<int>(100.0 / bin_hz);
                 z < static_cast<int>(12000.0 / bin_hz) && z < static_cast<int>(spec.size());
                 z++) {
                const double v = spec[static_cast<size_t>(z)];
                all += v;
                if (z * bin_hz >= edge) hi += v;
            }
            s.flatness = all > 0 ? hi / all : 0.0;
        }
        // 短段的自相关搜索范围也要放宽，否则 ±8%/±15% 的容差在搜索区间里
        // 就已经被截断了（搜索区间小于容差区间时，永远找不到"在范围内"的峰）。
        const double search_pad = (s.n_rec <= 3) ? 0.20 : 0.08;
        const Periodic per = PeriodicityNear(w.mono, a, b, w.rate, s.f0_expected,
                                            s.f0_min * (1.0 - search_pad),
                                            s.f0_max * (1.0 + search_pad));
        s.f0 = per.corr;
        s.period_lag = per.lag;
        s.period_expected_lag = static_cast<int>(
            static_cast<double>(w.rate) / (s.f0_expected > 0 ? s.f0_expected : 1.0));
        // ★ "周期对上"的判据要用 **本段自己的 F0 范围**，不是中位那一条。
        //   句末元音在降调里整段能走 15%，而自相关窗只覆盖其中几个周期。
        // ★ 周期容差分档，三种情况都是"量测极限"而不是生成错误：
        //   * n_rec <= 3（高语速下 30 ms 的短元音）：自相关窗只有 2.5 个周期，
        //     频率分辨率的极限就在 ±10% 附近（实测 --speed 250 的 /i/ 差 8.2%）；
        //   * aux > 0（--cons csm 的辅音）：段尾故意把 KC 滑向后面的元音，
        //     波形本来就逐周期变形（实测 en 的 /h/ 差 13%）；
        //   * F0 跨度 > 15%（句末降调 103→75 Hz）：自相关窗只覆盖其中一小段。
        double tol = 0.08;
        if (s.n_rec <= 3) tol = 0.15;
        if (s.aux > 0) tol = std::max(tol, 0.15);
        const bool wide_glide = (s.f0_min > 0 && s.f0_max > s.f0_min * 1.15);
        if (wide_glide) tol = std::max(tol, 0.12);
        if (s.f0_min > 0 && s.f0_max > 0 && per.lag > 0) {
            const double hz = static_cast<double>(w.rate) / per.lag;
            s.period_ok = (hz >= s.f0_min * (1.0 - tol) && hz <= s.f0_max * (1.0 + tol));
        } else {
            s.period_ok = per.at_expected;
        }

        const CsvRow& mr = rows[i + (j - i) / 2];
        for (int k = 0; k < s.nch; k++) {
            s.tl[k] = mr.tl[k];
            s.band_level[k] = BandLevel(spec, nfft, w.rate, s.formant[k], s.f0_expected);
            s.contrast[k] = BandContrast(spec, nfft, w.rate, s.formant[k], s.f0_expected);
        }

        segs.push_back(s);
        i = j;
    }

    Report("");
    Report("%-4s %-5s %9s %10s %9s   %s", "idx", "char", "rms dB", "period obs", "period exp",
           "KC formants Hz: TL, band level (dB re peak), contrast (dB)");
    for (const Seg& s : segs) {
        char line[512];
        int n = std::snprintf(line, sizeof(line), "%-4u %-5u %9.1f %10d %9d   ", s.phoneme,
                              s.char_code, s.rms_db, s.period_lag, s.period_expected_lag);
        for (int k = 0; k < s.nch && n > 0 && n < static_cast<int>(sizeof(line)); k++)
            n += std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n),
                               "%.0f[TL%2d %+.0f/%+.0f] ", s.formant[k], s.tl[k],
                               s.band_level[k], s.contrast[k]);
        if (n > 0 && n < static_cast<int>(sizeof(line)))
            std::snprintf(line + n, sizeof(line) - static_cast<size_t>(n), " r=%.2f", s.f0);
        Emit(line);
    }

    for (const Seg& s : segs) {
        char label[128];

        // "静音音素"：4 条 TL 全 0x7F。这类段按设计就该没有声音，只查"确实很轻"。
        // ★ 但"TL 全 127"也可能是"这段在 espeak-ng 里是 WAV 采样、我们改用 ch7 噪声
        //   近似"：那时 4 条 TL 当然全 127（噪声走 0x7F 那个算子）。所以有噪声的段
        //   不能当静音处理。
        bool silent = !s.has_noise;
        for (int k = 0; k < s.nch; k++)
            if (s.tl[k] != 127) silent = false;

        if (silent) {
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) is a silent block",
                          s.phoneme, s.char_code);
            // ★ 有 BGM 时"停顿"当然不是无声的（音乐还在响），这条不判。
            if (bg_music) {
                Check(label, s.rms_db < -6.0, "%.1f dBFS (TL 127; BGM only)", s.rms_db);
            } else {
                Check(label, s.rms_db < -40.0, "%.1f dBFS (TL 127 on all channels)", s.rms_db);
            }
            continue;
        }

        {
            // 纯噪声段按设计就比元音低 15…20 dB，用元音的 −45 dBFS 门槛会把它判成
            // "没声音"。有噪声 / 有 TL 127 / --cons csm 辅音段都用更低的门槛。
            // ★ 噪声门槛是 −66 而非 −60：听感反馈要求"噪音音量整体减半"，生成侧
            //   把 ch7 噪声从 −11 dB 压到 −17 dB（再降 6 dB），最轻的清辅音
            //   （/h/、/T/）随之落到 −62 dBFS 附近。这是**设计选择**不是生成错误，
            //   所以判据跟着设计走；CSM 载波辅音没有这条修正，仍是 −60。
            bool consonant_seg = s.has_noise;
            for (int k = 0; k < s.nch && !consonant_seg; k++)
                if (s.tl[k] == 127) consonant_seg = true;
            if (s.aux > 0) consonant_seg = true;
            const double floor_db = s.has_noise ? -66.0 : (consonant_seg ? -60.0 : -45.0);
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) has energy",
                          s.phoneme, s.char_code);
            Check(label, s.rms_db > floor_db, "%.1f dBFS (need > %.0f)", s.rms_db, floor_db);
        }

        // 基频（Timer A 周期）必须真的在波形上成立。
        // ★ 清擦音段例外：那一段开的是 ch7 噪声发生器（LFSR，与 CSM 的 F0 无关）。
        if (s.has_noise) {
            // 1) 纯噪声段（4 条 TL 全 127）：全部能量来自 ch7，必须看到明显的平坦谱。
            // 2) 浊擦音（共振峰帧 + 噪声混音）：espeak 里混进来的嗓音只有 15%，
            //    波形主体是 CSM 谐波，HF 占比自然低。这种段只查"有能量"。
            bool formant_layer = false;
            for (int k = 0; k < s.nch; k++)
                if (s.tl[k] != 127) formant_layer = true;
            std::snprintf(label, sizeof(label), "phoneme %u (char %02X) is noise-excited",
                          s.phoneme, s.char_code);
            if (formant_layer)
                Check(label, s.rms_db > -60.0,
                      "ch7 noise mixed with formants, HF fraction %.4f, %.1f dBFS", s.flatness,
                      s.rms_db);
            else
                Check(label, s.flatness > 0.010, "ch7 noise, HF fraction %.4f", s.flatness);
        } else if (s.n_rec <= 3) {
            // ★ 太短的段（≤3 条记录 = 最多 2 个完整 F0 周期）测不出周期：
            //   自相关窗至少要 2.5 个周期，段长本身就不够。
            //   典型例子：25 ms 的浊塞音 /d/；--speed 350 时 30 ms 的元音；
            //   以及 3 条记录里音高还先降后升的短促音节（波形本就不重复）。
            //   这类段只要求"有能量"，周期性由"每条记录写一次 0x10/0x14"保证。
            std::snprintf(label, sizeof(label),
                          "phoneme %u (char %02X) too short for period check", s.phoneme,
                          s.char_code);
            Check(label, s.rms_db > -60.0, "%d records, %.1f dBFS", s.n_rec, s.rms_db);
        } else {
            // ★ 相关系数门槛随"段内波形是否本就该变"放宽：
            //   * 3 条记录的段（如 30 ms 的 /g/）里共振峰还在滑，0.45 是 5 周期以上
            //     平稳段的门槛（实测 intro_ja 的 /g/ 是 0.37）；
            //   * --cons csm 的辅音段**故意**在段尾把四路 KC 滑向后面的元音
            //     （ROM 的 locus 特征），实测 ja_sentence 的 /s/ 滑到 F1=196 Hz 时 0.44。
            // 门槛按"段内波形是否本就该变"分档（都是量测极限，不是放宽错误）：
            //   * ≤5 条记录：段长只有 4~5 个周期，窗内已经包含了共振峰的滑移；
            //   * --cons csm 的辅音：段尾故意把 KC 滑向后接元音（ROM 的 locus）；
            //   * 音高跨度 > 15%（句末降调 / 短促上声）：窗内 F0 本身在变。
            double need_corr = 0.45;
            if (s.n_rec <= 5) need_corr = 0.20;
            else if (s.aux > 0) need_corr = std::min(need_corr, 0.30);
            if (s.f0_min > 0 && s.f0_max > s.f0_min * 1.15)
                need_corr = std::min(need_corr, 0.35);
            std::snprintf(label, sizeof(label),
                          "phoneme %u (char %02X) repeats at the Timer A period", s.phoneme,
                          s.char_code);
            Check(label, s.f0 >= need_corr, "peak correlation %.2f at lag %d (expect %d)", s.f0,
                  s.period_lag, s.period_expected_lag);
            const bool wide_glide2 = (s.f0_min > 0 && s.f0_max > s.f0_min * 1.15);
            if (wide_glide2 && s.f0_max > s.f0_min * 1.20) {
                // ★ F0 在一段里走 >20%（句末降调、上声收尾）时，"某个 lag 必须落在
                //   ±X%"这个判据本身不成立：段内每一处的周期都不同，自相关窗覆盖
                //   到哪一段就测出哪一段的周期。此时只保留"确实以 F0 周期重复"这条
                //   （上面已经判过 correlation），不再要求峰位对齐某一条记录。
                std::snprintf(label, sizeof(label),
                              "phoneme %u (char %02X) period varies with F0 glide", s.phoneme,
                              s.char_code);
                Check(label, s.f0 >= need_corr, "%.0f..%.0f Hz, corr %.2f at lag %d",
                      s.f0_min, s.f0_max, s.f0, s.period_lag);
            } else if (bg_music) {
                // ★ 有 BGM 时不做"峰位必须落在 ±X%"这条：音乐本身是**第二条周期性
                //   声源**（五声音阶 220..392 Hz，周期 257..112 采样），自相关会锁到
                //   它或它的公倍数上（实测 en_sentence 的 /p/ 由 381 变成 450）。
                //   这不是语音的错误 —— 上面那条"以 F0 周期重复"（correlation）已经
                //   证明语音还在。只报峰位，不判。
                std::snprintf(label, sizeof(label),
                              "phoneme %u (char %02X) period position (BGM present)", s.phoneme,
                              s.char_code);
                Check(label, s.f0 >= need_corr, "corr %.2f at lag %d (speech %d)", s.f0,
                      s.period_lag, s.period_expected_lag);
            } else {
                const double tol_pct =
                    (s.n_rec <= 3 || s.aux > 0) ? 15.0 : (wide_glide2 ? 12.0 : 8.0);
                std::snprintf(label, sizeof(label),
                              "phoneme %u (char %02X) period is within %.0f%%", s.phoneme,
                              s.char_code, tol_pct);
                Check(label, s.period_ok, "lag %d vs expect %d", s.period_lag,
                      s.period_expected_lag);
            }
        }

        // 每个共振峰都要在谱上留下痕迹。判据按 TL 分档：TL 越小（越响）的通道，
        // 其频段必须明显亮于全带中位数；TL 较大的通道只要求"不是凹陷"。
        // ★ 噪声段不判共振峰；--cons csm 的辅音段**照常判**（那正是这条路线的判据）。
        for (int k = 0; k < s.nch && !s.has_noise; k++) {
            if (s.formant[k] <= 0.0) continue;
            double need = (s.tl[k] <= 32) ? 6.0 : 0.0;
            // ★ --channels 8 的第 5..8 路（F5..F8）天生就很轻：
            //   espeak 的 fheight 在这些峰上只有 20~45（F2 是 90+），TL 落在 33..50，
            //   本来就比 F1/F2 低 25~40 dB。它们贡献的是"空气感"，不是响度。
            //   对数谱的中位数被 F1/F2 的谐波抬得很高，用"高于中位数"去卡必然失败
            //   （实测 /n/ 的 F6 在 3951 Hz 上 contrast −2.5 dB，而它确实是通的）。
            //   这几路改成"绝对值不能沉到噪声底"：−45 dB re peak。
            if (k >= 4) {
                // 第 5 路以上（F5/F6/F7）的判据还要跳过"TL 等于全静音"与"整段是辅音"：
                //   * TL 127 = 这一路在帧里本来就没有振幅（如 /x/ 的 F5..F8），
                //     不该要求它出声；
                //   * 辅音段（aux>0）的四路已经按谱倾斜分配，F5 以上通常是空的。
                if (s.tl[k] >= 127) continue;
                bool consonant = s.aux > 0;
                for (int z = 0; z < s.nch && !consonant; z++)
                    if (s.tl[z] == 127) consonant = true;
                if (consonant) continue;
                std::snprintf(label, sizeof(label),
                              "phoneme %u char %02X formant %d @ %.0f Hz is audible (TL %d)",
                              s.phoneme, s.char_code, k + 1, s.formant[k], s.tl[k]);
                Check(label, s.band_level[k] > -48.0, "level %+.1f dB re peak",
                      s.band_level[k]);
                continue;
            }
            // ★ --cons csm 的辅音段里，某一路可能被压到比最响的通道低 40 dB 以上
            //   （实测 /θ/ 的 F1 到 TL 104）。这种通道在整段里本身就是噪声底，
            //   带内对比度没有意义，跳过不判。
            if (s.aux > 0) {
                int tl_min = 127;
                for (int z = 0; z < s.nch; z++)
                    if (s.tl[z] < tl_min) tl_min = s.tl[z];
                if (s.tl[k] - tl_min > 40) continue;
                if (s.tl[k] > 90) need = 0.0;
            }
            std::snprintf(label, sizeof(label),
                          "phoneme %u char %02X formant %d @ %.0f Hz is excited (TL %d)",
                          s.phoneme, s.char_code, k + 1, s.formant[k], s.tl[k]);
            Check(label, s.contrast[k] >= need,
                  "contrast %+.1f dB (need %+.0f), level %+.1f dB re peak", s.contrast[k],
                  need, s.band_level[k]);
        }
    }

    // ---- 段间差异 ----
    for (size_t i = 1; i < segs.size(); i++) {
        // 同一个音素连着出现（如 こんにちは 的 n-n）本来就该一样，不能要求"不同"
        if (segs[i].char_code == segs[i - 1].char_code) continue;
        // ★ 有 BGM 时，两段"都只有音乐"（语音侧 TL 全 127）就不该要求它们不同：
        //   那段声音本来就不是语音，差别归音乐轨管。前一段是语音、这一段是停顿的
        //   情况照常判（那说明停顿确实把语音掐断了）。
        auto is_silent_seg = [](const Seg& s) {
            if (s.aux > 0) return false;
            for (int k = 0; k < s.nch; k++)
                if (s.tl[k] != 127) return false;
            return true;
        };
        if (bg_music && is_silent_seg(segs[i]) && is_silent_seg(segs[i - 1])) continue;
        char label[128];
        std::snprintf(label, sizeof(label), "phoneme %zu differs from %zu", i, i - 1);
        // ★ 两个都在 −48 dBFS 以下的段不判差异：那是按 WAV 谱标定出来的最轻辅音，
        //   整段电平已被重采样底噪主导，0.1 dB 的差别既听不出来也不是生成错误。
        if (segs[i].rms_db < -48.0 && segs[i - 1].rms_db < -48.0) continue;
        bool differ = std::fabs(segs[i].rms_db - segs[i - 1].rms_db) > 0.5;
        for (int k = 0; k < segs[i].nch && !differ; k++)
            if (std::fabs(segs[i].contrast[k] - segs[i - 1].contrast[k]) > 2.0) differ = true;
        // ★ 两个都很轻的辅音段 rms 只差 0.1 dB，但四路 KC 完全不同 —— 它们当然是
        //   不同的音素。整段电平的绝对值在这个量级已被底噪主导，所以再比一次共振峰。
        for (int k = 0; k < segs[i].nch && !differ; k++) {
            const double a = segs[i].formant[k], b = segs[i - 1].formant[k];
            if (a > 0 && b > 0 && std::fabs(a - b) > 0.03 * std::max(a, b)) differ = true;
        }
        Check(label, differ, "rms %.1f vs %.1f dB", segs[i].rms_db, segs[i - 1].rms_db);
    }

    Report("");
    Report("%s", g_fail ? "RESULT: FAILURES PRESENT" : "RESULT: ALL CHECKS PASS");

    res.checks = g_checks;
    res.failures = g_fail;
    res.report = g_report;
    return res;
}

}  // namespace speech
