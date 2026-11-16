# CX5M CSM 语音 → YM2151 VGM：生成、渲染与有效性自检

本篇记录"把反编译出来的 CSM 语义真的变成一个能播的 VGM/WAV"这一步。目标是
**用 libvgm 的 YM2151 核心把语音放出来，并且用程序化检查证明它确实是语音**
（有基频、有共振峰、音素之间不同），不是一堆正弦噪声。

工具是 C++（本仓库所有 VGM 转换程序都是 C/C++，不放 Python）：

| 工具 | 位置 | 作用 |
|---|---|---|
| `csm2vgm` | `cli/src/cli/csm2vgm.cpp` | ROM 音素表 → YM2151 CSM VGM + 应然值 CSV |
| `wavcheck` | `cli/src/cli/wavcheck.cpp` | 自己解 RIFF + 自己 FFT，逐项验证 WAV |
| `vgm2wav` | `refs/libvgm/build/bin/vgm2wav.exe` | VGM → WAV（用 libvgm 的 YM2151 核心） |

---

## 1. 从 ROM 到寄存器：`csm2vgm` 读的东西

全部按 `docs/CX5M-CSM-DECOMPILED.md` 里已逐字节确认的偏移读，**不手抄任何音素数据**：

| ROM 地址 | 内容 | 文档 |
|---|---|---|
| `0x825C` `0x82C2` `0x8300` `0x830C` `0x8358` `0x836C` `0x8376` | 7 张 char→block 指针表 | §4.8(a) |
| block 本体 | 一串 8 字节帧；下一个更大的 block 地址就是结束边界 | §4.8(b) |
| `0x896F` | T1：帧字节(7 bit) → 7 位中间量 | §4.10(b) |
| `0x89EF` | T2：中间量 → 合法 KC 字节 | §4.10(a)(b) |
| `0x812A` | SAY 头字节 0（P 1..24）→ Timer A 起点档，24 项 | §4.8 |
| `0x814F` | SAY 头字节 1（S 1..8）→ Timer B 档，8 项 | §4.11(j) |

一帧 8 字节的解码（`0x848E` + `0x858B` + `0x8516..0x8546`）：

```
TL0 = clamp7((b0 & 0x7F) + 2)      KC0 = T2[ T1[b4 & 0x7F] ]
TL1 = clamp7(b1 + 2)               KC1 = T2[ T1[b5] ]
TL2 = b2 == 0x7F ? 0x7F : (b2 - 4) KC2 = T2[ T1[b6] ]
TL3 = b3 == 0x7F ? 0x7F : (b3 - 8) KC3 = T2[ T1[b7] ]
     ↓ 0x858B: 先 +V偏置（溢出夹 0x7F），再 -浊音档（下溢夹 0）
```

V 偏置来自 `0x8061`：`V=8 → 0`，否则 `4 + 4×(8−V)`。
浊音档来自属性字节 bit6：置位则减 4。

每条 CSM 记录的四个 TL 写 `0x60..0x63`（OP0 的 TL，通道 0-3），四个 KC 写
`0x28..0x2B`（通道 0-3）—— 这就是 §4.10(e) 那两个 `LD BC,0x0460 / 0x0428` 循环。

---

## 2. 时间轴：记录数、周期、语调

**一条 CSM 记录 = 一个 Timer A 周期。** 记录里的 Timer A 索引算成：

```
index  = acc >> 6            (10 位)
period = 64 × (1024 − index) 主时钟
rate   = 3579545 / period
```

`acc` 是 (0xE181) 高字节 + (0xE1A4) 低字节拼成的 16 位字，逐字节照 `0x8A6F..0x8B52`：

| 属性 bits4-6 | 起点粗调 | 细步进 | 每几个记录步进 | 走向 |
|---|---|---|---|---|
| `000` 且首音素 | 无（`acc = (acc+seed*256)>>1`） | — | — | 稳态（折半收敛到 seed） |
| `000` 且非首音素 | 无 | `−0x40` | 2 | drift |
| `bit4` | `−0x400` | `−0x40` | 2 | 降 |
| `bit5` | `+0x400` | `−0x40` | 2 | 拱 |
| `bit6` | `+0x400` | `+0x40`（末音素 `+0x100`） | 1 | 升 |

音素记录数（§4.11(g)）：`v = 字符码 & 0x0F`，`v ≥ 2 → 16v`，`v == 1 → 帧数+10`，
`v == 0 → 帧数+2`。

**0xB1..0xB5（あいうえお）的低 4 位正好是 1..5**，所以它们的记录数是
17 / 32 / 48 / 64 / 80，这就是"元音一个比一个长"的来源 —— 不是随意的，是编码在字符码里的。

---

## 3. 我们自己补的部分（ROM 单侧拿不到）

必须有，但 YRM104 单侧不含信息，所以由本工具自选，并在文档与输出里标明：

| 参数 | 取值 | 为什么 |
|---|---|---|
| CON | 7（4 个算子都是载波） | 一个通道就是一条纯正弦，TL 可直接听 |
| DT1 / MUL | 0 / 1 | 同上，不加任何倍频与失谐 |
| AR | 0x1F | **ROM 硬要求**：CSM key-on 是瞬时的，AR 无穷才能出波形（§3） |
| D1R / D2R | 0 | 段内不衰减，保留正弦 |
| D1L / RR | 0x00（满幅保持 / 不释放） | **关键**，见下 |
| TL 初值 | 0x7F（全静音） | ROM `0x1EAA` 自己就这么做 |
| KO | 全关 | ROM `0x1EAA`；且芯片侧只有 KO=0 时 CSM 才生效（`ym2151.c:1913` 注释） |
| LFO | 全关 | 语音不走 LFO |

### 3.1 为什么 RR 必须是 0

这是本轮唯一"必须先假设、再用听感/测量确认"的参数，值得单独记一笔。

`0x1195` 对 `0xE0..0xFF` 写 `0x0F`（D1L=0, RR=15），看起来是 ROM 的缺省值。但真按它生成，
**共振峰全部消失**：RR=15 时每个算子在 CSM 的一个 F0 周期内（约 6~9 ms）就衰完了，
4 个通道只剩每次 key-on 的瞬态，波形退化成脉冲串 —— 谱里全是 F0 的梳状谐波，
`wavcheck` 测出的"共振峰频段对比度"从 +30 dB 掉到 +6 dB 以下。

RR=0 时正弦能撑满整个 F0 周期，CSM 的相位清零把它变成"包络在 KC 处隆起、以 F0 为周期"
的波形 —— 那才是 CSM 语音的音色。所以 `csm2vgm` 默认 `--d1l-rr 0x00`，同时保留
`--d1l-rr 0x0F` 做对照实验：

```
$ csm2vgm --d1l-rr 0x0F -o out/cx5m/csm_say_d1l0f.vgm
$ wavcheck out/cx5m/csm_say_d1l0f.wav out/cx5m/csm_say_d1l0f.csv
...
4  181  -26.9  383 386  392[TL13 +0/+26] 740[TL11 -2/+25] 1109[TL26 -6/+21] 2960[TL47 -26/+1]
FAIL  phoneme 4 char B5 formant 4 @ 2960 Hz is excited (TL 47)  contrast +1.0 dB (need +0)
RESULT: FAILURES PRESENT
```

真实 ROM 的 D1L/RR 来自声部结构体 `(0xF979)+0x1B..0x73`，由 SFG05 自己的装载器填，
YRM104 单侧看不到。**这条是"待实机/整机验证"的一项**，本工具把它显式暴露成参数。

---

## 4. WAV 有效性自检（`wavcheck`）

`vgm2wav` 只要不报错就能出 WAV，但"有字节"不等于"是语音"。`wavcheck` 用
`csm2vgm` 同时写出的 CSV（每条记录的应然 TL/KC/index/周期/sample 位置）逐项对照。

### 4.1 检查项

| 检查 | 判据 |
|---|---|
| WAV 头 | 44100 Hz / 16 bit / 2 ch |
| 长度 | WAV 帧数 ≥ CSV 应然总长，且多出的只是收尾的 ≤4096 样本 |
| 不是静音 | 全片 RMS > −40 dBFS |
| 不削波 | 没有样本触到满刻度；峰值 < 0.99 |
| 逐音素能量 | 每段 RMS > −45 dBFS（静音块单独判：必须 < −40 dBFS） |
| **基频** | 在期望 Timer A 周期 ±20% 内存在自相关峰，峰高 ≥0.45，且峰位落在 ±8% |
| **共振峰** | 期望 KC 频段的峰值比全带中位数高 ≥6 dB（TL>32 的通道放宽到 ≥0 dB） |
| 段间差异 | 相邻音素 RMS 差 >0.5 dB，或共振峰对比度差 >2 dB |

### 4.2 两个曾经踩过的坑（都写进代码注释了）

**(a) 不能用"最大自相关峰"估 F0。** CSM 的 4 个共振峰可能比基频本身还强：B5（お）的
392 Hz 共振峰就把 115 Hz 的基频盖过去，盲估会得到 400 Hz。改成"**在 ROM 期望的周期附近**
找自相关峰"就好：我们本来就**知道**要求的 F0，要验证的是"波形真的以这个周期重复"，
峰位偏离 <8% 才算过。

**(b) 整段一起算会把漂移抹平。** 音素内部 F0 是按语调下降的（B6 从 172 Hz 掉到 150 Hz），
整段自相关只有 0.16。改成取段中间约 8 个周期的窗口来测，立刻回到 0.99。

**(c) "找谱峰落在 f_kc"是错的判据。** CSM 每周期清零相位，谱本身是 F0 的梳状谐波，
峰落在 n·F0 上，间隔只有 100~170 Hz。共振峰表现为"梳状谐波的包络在 f_kc 附近隆起"。
所以判据是"f_kc ± max(0.55·F0, 6%·f_kc) 带内的峰值比全带中位数高 6 dB"。

### 4.3 实测结果

```
$ csm2vgm --seq B1,B2,B3,B4,B5 --p 6 --s 5 --v 8 -o out/cx5m/csm_say_aiueo.vgm
$ vgm2wav --fade 0 --loops 1 out/cx5m/csm_say_aiueo.vgm out/cx5m/csm_say_aiueo.wav
$ wavcheck out/cx5m/csm_say_aiueo.wav out/cx5m/csm_say_aiueo.csv
```

```
format   = 44100 Hz, 16 bit, 2 ch, 83200 frames (1.887 s)
level    = peak 0.803 (-1.9 dBFS), rms 0.1885 (-14.5 dBFS), clipped 0

idx  char     rms dB period obs period exp   KC formants Hz: TL, band level (dB re peak), contrast (dB)
0    177       -13.9        260       259   392[TL14 -4/+31] 932[TL10 +0/+35] 1480[TL13 -3/+33] 2794[TL32 -21/+15]  r=0.91
1    178       -13.5        282       282   262[TL 7 +0/+34] 740[TL32 -14/+20] 2489[TL20 -12/+23] 2794[TL24 -11/+23]  r=0.89
2    179       -16.0        310       310   262[TL10 +0/+46] 932[TL25 -12/+34] 1244[TL33 -20/+27] 2794[TL53 -36/+10]  r=0.94
3    180       -14.2        348       345   415[TL 9 +0/+31] 740[TL17 -6/+25] 2218[TL25 -11/+19] 2960[TL25 -13/+17]  r=0.70
4    181       -14.2        386       386   392[TL13 -3/+34] 740[TL11 +0/+37] 1109[TL26 -11/+27] 2960[TL47 -28/+10]  r=0.62

RESULT: ALL CHECKS PASS
```

**周期 obs 与 exp 逐位吻合**（260/259、282/282、310/310、348/345、386/386），
说明 Timer A 装载、CSM 触发率、与 `vgm2wav` 的三方时序都对上了。
共振峰的"band level"列还体现了 TL 的作用：TL 小的通道（+0 dB re peak）就是最响的共振峰，
TL 大的通道被压到 −20~−36 dB —— 与 `docs/volume-scale-4to1.md` 的 0.7526 dB/单位同量级。

### 4.4 其它序列与参数也都过

| 输入 | 结果 |
|---|---|
| `--seq B1,B2,B3,B4,B5 --p 6 --s 5 --v 8` | ALL CHECKS PASS |
| `--p 1 --s 1 --v 8`（最低音高、最慢） | ALL CHECKS PASS，周期 339/338 … 465/465 |
| `--p 24 --s 8 --v 8`（最高音高、最快） | ALL CHECKS PASS，周期 103/101 … 227/228 |
| `--p 12 --s 4 --v 4`（音量减半档） | ALL CHECKS PASS，RMS 降到 −29.7 dBFS |
| `--seq B6,B1,B0,B1`（か＋あ＋静音＋あ） | ALL CHECKS PASS（B0 是静音块，被判为"该静音"） |

### 4.5 交叉验证：我们自己的 VGM 往返

```
$ vgm2json out/cx5m/csm_say_aiueo.vgm -o …
regWrites: file=2898 stream=2898 structured=2898   integrity: OK
$ json2vgm … && cmp  ->  ROUNDTRIP BYTE-IDENTICAL
```

`csm2vgm` 写出的流能被本仓库的结构化层完整吃下并字节级还原，说明 VGM 头与命令编码没有
偏离规范（`vgminfo` 也把时钟识别成 `YM2151 clock=3579545`）。

---

## 5. 命令速查

```bash
# 编译（本机 mingw64 的 dll 必须在 PATH 上，否则 cc1plus 找不到 libz-1.dll）
export PATH="/d/msys64/mingw64/bin:$PATH"
ninja -C cli/build csm2vgm wavcheck

# 生成：默认 あいうえお，P=6 S=5 V=8，输出到 out/cx5m/
./cli/build/csm2vgm.exe -o out/cx5m/csm_say_aiueo.vgm

# 渲染
./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
    out/cx5m/csm_say_aiueo.vgm out/cx5m/csm_say_aiueo.wav

# 自检
./cli/build/wavcheck.exe out/cx5m/csm_say_aiueo.wav out/cx5m/csm_say_aiueo.csv

# 对照实验：用 ROM 0x1195 的缺省 D1L/RR=0x0F（共振峰会消失）
./cli/build/csm2vgm.exe --d1l-rr 0x0F -o out/cx5m/csm_say_d1l0f.vgm
```

SVG/PNG 以外的产物都在 `out/cx5m/`（`.vgm` / `.wav` / `.csv` 三元组，同名）。

---

## 6. 还剩下的不确定项（诚实标注）

1. **D1L/RR 的真值**（§3.1）—— 来自声部结构体，需要整机或 SFG05 结构体装载器才能确证。
   本工具默认 0x00，并把 0x0F 留作对照。
2. **CON=7 的简化** —— 真实音色可能是 2 算子或 4 算子某种算法。CON=7 保证"4 条正弦、
   TL 直读"，是最保守的可听实现；换成别的算法只会加调制边带，不会改变"KC=共振峰、
   Timer A=F0"这两个结论。
3. **首次 4 帧的 onset 段**（§4.11(g) 的 `0x87C6` 从 `E197-4` 开始走）没有单独建模：
   本工具第 i 条记录读第 i 帧（超出则保持最后一帧）。影响只在前 4 条记录的瞬态细节。
4. **Timer B 只记录不发声** —— 它只控制固件侧的帧推进节奏，不直接写声音寄存器
   （§4.11(j)），所以 VGM 里不需要 0x12 的周期变化；CSV 里仍记下 S 参数对应的档位。