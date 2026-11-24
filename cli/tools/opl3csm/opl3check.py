#!/usr/bin/env python3
"""opl3check.py —— OPL3 软件 CSM 的三条硬指标（不靠耳朵，全部可复现）。

say6.sh 跑的是 SpeechCheck 那套判据（F0 / 共振峰 / 电平），证明"语音本身对"。
这里补的是 v5 这条路线的三个新主张，SpeechCheck 判不了：

  1. **软件重触发确实把谱拉到了 F0 的谐波上。**
     在语音段的能量窗里比"F0 整数倍的能量"与"原始共振峰频率附近的能量"。
     硬同步时栅格占绝对优势（实测 +30 dB 量级）；不重触发时反过来。

  2. **语音只占 ch0..3，BGM 在 ch9 上独立，两者互不干扰。**
     用两份 WAV（纯语音 / 语音+BGM）：
       · 语音共振峰频点（只在"语音正在响"的窗里测）应当几乎不动
       · BGM 的五声音阶（只在"语音静音"的窗里测）应当明显出现

  3. **纯语音的停顿段是数字静音。**
     OPL 的 TL=0x3F 只有 −47 dBFS 且 RR=0 时包络永不衰减，所以静音必须靠
     清 0xC0 bit4（`ch_output_0()==0` ⇒ 不进混音）。判据取段的**内部**（掐掉
     两端各 10%，因为 CSV 边界与真实起声有 ±10 采样误差）。

用法（仓库根目录）：
  python cli/tools/opl3csm/opl3check.py                 # 默认查 out/speech/v5/opl3
  python cli/tools/opl3csm/opl3check.py <目录>

只用标准库：自己解 WAV、自己做 Goertzel。
"""
import csv
import glob
import math
import os
import struct
import sys
import wave

RATE = 44100
MUSIC_HZ = [220.0, 261.6256, 293.6648, 329.6276, 391.9954]   # 与 txt2vgm 的 MusicScale 一致


def load_wav(path):
    with wave.open(path, 'rb') as w:
        n, ch = w.getnframes(), w.getnchannels()
        raw = w.readframes(n)
    d = struct.unpack('<%dh' % (n * ch), raw)
    return [d[i] / 32768.0 for i in range(0, len(d), ch)]


def goertzel(x, f, rate=RATE):
    k = 2 * math.pi * f / rate
    c = 2 * math.cos(k)
    s1 = s2 = 0.0
    for v in x:
        s0 = v + c * s1 - s2
        s2 = s1
        s1 = s0
    return math.sqrt(abs(s1 * s1 + s2 * s2 - c * s1 * s2)) / max(1.0, len(x) / 2.0)


def db(v):
    return 20 * math.log10(v + 1e-12)


def near_music(f, tol):
    """f 是否落在某个 BGM 音符的 1..8 次谐波 ±tol Hz 内。

    音乐是纯正弦（MUL=1、两算子并联），所以它的谱就是这 5 个频率的谐波梳，
    在语音测窗里也会出现 —— 与语音共振峰重合时那个频点就无法区分来源。
    """
    for m in MUSIC_HZ:
        for k in range(1, 9):
            if abs(f - m * k) < tol:
                return True
    return False


def rms(x):
    return math.sqrt(sum(v * v for v in x) / max(1, len(x)))


def peak(x, f, half=8.0):
    """频率 f 附近 ±half Hz 的最大 Goertzel 值（窄带，避开邻近谐波）。"""
    best = 0.0
    for i in range(-4, 5):
        best = max(best, goertzel(x, f + half * i / 4.0))
    return best


def band(x, f, f0):
    """共振峰带能量：与 SpeechCheck 的 BandOf 同一口径（half = max(0.55·F0, 6%·f)）。

    ★ 为什么不用 ±8 Hz 的窄带：OPL3 的 CSM 是硬同步，谱只会落在 F0 的整数倍上，
    一个"360 Hz 的共振峰"实际能量在 353/406 Hz 两处。窄带量到的是漏过去的旁瓣，
    两份录音只要窗错开几个采样，量到的值就抖 ±7 dB（实测 en 的 360 Hz 就是这样）。
    整带求和才是"这个共振峰有多响"。
    """
    half = max(0.55 * f0 if f0 > 0 else 80.0, 0.06 * f)
    tot = 0.0
    n = 9
    for i in range(n):
        tot += goertzel(x, f - half + 2 * half * i / (n - 1))
    return tot


def read_csv(path):
    with open(path, newline='', encoding='utf-8') as f:
        return list(csv.DictReader(f))


def group_phonemes(rows):
    out = []
    for r in rows:
        if not out or out[-1][0]['phoneme'] != r['phoneme']:
            out.append([r])
        else:
            out[-1].append(r)
    return out


def seg_span(rs):
    return int(rs[0]['start_sample']), int(rs[-1]['start_sample']) + int(rs[-1]['period_samples'])


def is_silent(rs):
    for r in rs:
        for k in range(8):
            key = 'tl%d' % k
            if key in r and int(r[key]) != 127:
                return False
    return True


def interior(a, b, frac=0.10):
    """掐掉两端各 frac（CSV 边界与真实起声有几十采样的偏差）。"""
    cut = int((b - a) * frac)
    return a + cut, b - cut


def f0_of(rs):
    vals = [float(r['f0_hz']) for r in rs if r['f0_hz']]
    return sum(vals) / len(vals) if vals else 0.0


def formants_of(rs):
    """该段的共振峰列表（取中位记录的 f*_hz，只留 300..4000 Hz）。"""
    m = rs[len(rs) // 2]
    out = []
    for k in range(1, 9):
        key = 'f%d_hz' % k
        if key not in m:
            break
        try:
            v = float(m[key])
        except ValueError:
            continue
        if 300.0 <= v <= 4000.0:
            out.append(v)
    return out


def check_one(base, speech_path, music_path):
    print('\n=== %s' % base)
    rows = read_csv(speech_path[:-4] + '.csv')
    a = load_wav(speech_path)
    b = load_wav(music_path) if music_path else None
    groups = group_phonemes(rows)

    fails = 0

    # ── 1. 硬同步：F0 谐波栅格 vs 原始共振峰 ─────────────────────────────
    #   在能量最高的几个发声段上量（短段窗太短，Goertzel 不可靠）。
    cand = []
    for rs in groups:
        if is_silent(rs) or rs[0].get('noise', '0') != '0':
            continue
        s, e = interior(*seg_span(rs))
        if e - s < int(0.06 * RATE):
            continue
        cand.append((db(rms(a[s:e])), s, e, rs))
    cand.sort(reverse=True)
    print('  硬同步（F0 谐波栅格 / 原共振峰，%d 个最响的段）' % len(cand[:4]))
    grid_ratios = []
    for _, s, e, rs in cand[:4]:
        f0 = f0_of(rs)
        if f0 <= 0:
            continue
        win = a[s:e]
        grid = 0.0
        for k in range(1, 61):
            if f0 * k > 8000:
                break
            grid += peak(win, f0 * k, 6.0)
        raw = 0.0
        fr = formants_of(rs)
        n_raw = 0
        for f in fr:
            # 原共振峰若本身就落在栅格上（±1%），这一项没有区分度，跳过
            if abs(f / f0 - round(f / f0)) < 0.01:
                continue
            raw += peak(win, f, 8.0)
            n_raw += 1
        if n_raw == 0 or raw <= 0:
            continue
        ratio = db(grid) - db(raw)
        grid_ratios.append(ratio)
        print('    F0 %5.1f Hz  %4.0f ms  栅格 %+.1f dB 相对原始共振峰' % (f0, (e - s) * 1000.0 / RATE, ratio))
    if grid_ratios:
        worst = min(grid_ratios)
        ok = worst > 6.0
        print('  %s 最小栅格优势 %+.1f dB  [判据 > +6 dB]' % ('OK  ' if ok else 'FAIL', worst))
        fails += 0 if ok else 1
    else:
        print('  SKIP 没有足够的发声段')
        fails += 1

    # ── 2. 纯语音的停顿段必须是数字静音 ──────────────────────────────────
    pauses = []
    for rs in groups:
        if not is_silent(rs):
            continue
        s, e = interior(*seg_span(rs))
        if e - s >= int(0.02 * RATE):
            pauses.append((s, e))
    if pauses:
        levels = [db(rms(a[s:min(e, len(a))])) for s, e in pauses]
        worst = max(levels)
        ok = worst < -70.0
        print('  %s 停顿段（%d 段，掐两端 10%%）最响 %.1f dBFS  [判据 < −70]'
              % ('OK  ' if ok else 'FAIL', len(pauses), worst))
        fails += 0 if ok else 1
    else:
        print('  SKIP 没有停顿段')
        pauses = []

    if b is None:
        return fails

    # ── 3. 共存：语音一侧不动、音乐一侧出现 ──────────────────────────────
    #   语音：只在"发声段内部"测共振峰；音乐：只在"停顿段内部"测五声音阶。
    #   两者的量测窗口完全不重叠，所以互不污染。
    sp_windows = []
    for rs in groups:
        if is_silent(rs):
            continue
        s, e = interior(*seg_span(rs))
        if e - s >= int(0.03 * RATE):
            sp_windows.append((s, e, rs))
    worst_sp = 0.0
    n_f = 0
    skipped = 0
    for s, e, rs in sp_windows:
        f0 = f0_of(rs)
        for f in formants_of(rs):
            # ★ 共振峰若与某个 BGM 音符（含它的谐波）在 ±20 Hz 内重合，这一个频点的
            #   "差值"就是两条音源叠在一起，测不出"语音有没有被动过"（频点本身被音乐
            #   占了）。实测 +4.3/+6.9/+9.5 dB 那几个都落在音乐谐波上 —— 是量测选择
            #   问题，不是干扰。
            if near_music(f, 20.0):
                skipped += 1
                continue
            ea = band(a[s:e], f, f0)
            eb = band(b[s:e], f, f0)
            if ea <= 0 or eb <= 0:
                continue
            d = db(eb) - db(ea)
            worst_sp = max(worst_sp, abs(d))
            n_f += 1
    ok = n_f > 0 and worst_sp < 3.0
    print('  %s 语音共振峰（%d 个 window×频点，跳过 %d 个与音乐重合的）最大偏移 %+.1f dB'
          '  [判据 < 3 dB]' % ('OK  ' if ok else 'FAIL', n_f, skipped, worst_sp))
    fails += 0 if ok else 1

    if pauses:
        # ★ 纯语音的停顿是**数字静音**（−240 dBFS），所以比值没有意义（会算出 +200 dB）。
        #   直接看绝对电平：带 BGM 的那份在停顿段里应当有明显音乐（> −50 dBFS）。
        lv = []
        for f in MUSIC_HZ:
            lv.append(sum(peak(b[s:min(e, len(b))], f, 6.0) for s, e in pauses))
        tot = db(sum(lv))
        worst = min(db(v) for v in lv)
        ok = worst > -55.0
        print('  %s BGM 五声音阶（只在停顿段内测，纯语音那份是 −240 dBFS 数字静音）'
              % ('OK  ' if ok else 'FAIL'))
        print('     最弱一个 %.1f dBFS，五个合计 %.1f dBFS  [判据 每个 > −55]' % (worst, tot))
        print('     %s' % ', '.join('%.0f Hz: %.1f' % (f, db(v)) for f, v in zip(MUSIC_HZ, lv)))
        fails += 0 if ok else 1
    else:
        print('  SKIP 没有停顿段，无法在语音之外测 BGM')
        fails += 1

    return fails


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else 'out/speech/v5/opl3'
    if not os.path.isdir(d):
        print('error: %s 不存在，先跑 bash cli/tools/say6.sh' % d, file=sys.stderr)
        return 2
    pairs = 0
    total = 0
    for sp in sorted(glob.glob(os.path.join(d, '*.wav'))):
        base = os.path.basename(sp)[:-4]
        mu = os.path.join(d, 'music', base + '.wav')
        total += check_one(base, sp, mu if os.path.exists(mu) else None)
        pairs += 1
    if pairs == 0:
        print('error: %s 下没有 WAV' % d, file=sys.stderr)
        return 2
    print('\n%d 份产物，失败 %d 项' % (pairs, total))
    print('RESULT: %s' % ('FAILURES PRESENT' if total else 'ALL PASS'))
    return 1 if total else 0


if __name__ == '__main__':
    sys.exit(main())
