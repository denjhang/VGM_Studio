# `out/cx5m/` —— CX5M CSM 语音的生成物

来源与原理见 [`docs/CX5M-CSM-VGM-OUTPUT.md`](../../docs/CX5M-CSM-VGM-OUTPUT.md)。
本目录下每个 `.vgm` 都配一个同名 `.csv`（每条 CSM 记录的**应然寄存器值**）和一个
同名 `.wav`（用 libvgm 的 YM2151 核心渲染）。

| 文件 | 内容 |
|---|---|
| `csm_say_aiueo.*` | 默认示例：`--seq B1,B2,B3,B4,B5`（あ・い・う・え・お），P=6 S=5 V=8 |
| `csm_p1_s1_v8.*` | 最低音高（P=1）、最慢（S=1）、满音量 → 帧周期最长（339→465 样本） |
| `csm_p24_s8_v8.*` | 最高音高（P=24）、最快（S=8） → 帧周期最短（103→228 样本） |
| `csm_p12_s4_v4.*` | 音量档 V=4（TL 偏置 20） → RMS 比 V=8 低约 15 dB |
| `csm_say_ka_a.*` | `--seq B6,B1,B0,B1`：か＋あ＋静音块（B0 → 0xB391）＋あ，用来验证"该出声的出声、该静音的静音" |
| `csm_say_d1l0f.*` | **对照实验**：`--d1l-rr 0x0F`（ROM `0x1195` 的缺省值）。共振峰被 RR 抹掉，`wavcheck` 会报 FAIL —— 用来证明"RR 必须取 0"这条结论 |
| `csm_say_rt.vgm` | `csm_say_aiueo.vgm` 经 `vgm2json` → `json2vgm` 往返的结果，与原件**字节相同** |

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"      # 本机 mingw64 的 dll 必须在 PATH 上
ninja -C cli/build csm2vgm wavcheck

./cli/build/csm2vgm.exe --seq B1,B2,B3,B4,B5 --p 6 --s 5 --v 8 \
    -o out/cx5m/csm_say_aiueo.vgm
./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
    out/cx5m/csm_say_aiueo.vgm out/cx5m/csm_say_aiueo.wav
./cli/build/wavcheck.exe out/cx5m/csm_say_aiueo.wav out/cx5m/csm_say_aiueo.csv
```

`csm2vgm` 需要 `refs/cx5m-csm/rom/YRM104.rom`（二进制不入库，见该目录 `MANIFEST.md`
的 SHA-256）。`--seq` 收十六进制字符码，字符码本身既是 char→block 表的索引，
也是"属性字节"（bits4-6 = 语调走向，低 4 位 = 音素时长档）。