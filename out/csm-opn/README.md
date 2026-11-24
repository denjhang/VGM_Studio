# out/csm-opn —— CSM 在 YM2203 / YM3812 上的成品与实测产物

工具：`cli/build/csm2203.exe`（源码 `cli/src/cli/csm2203.cpp`）。
原理、寄存器细节、模拟器支持矩阵全部在 [`docs/CSM-OPN-OPL.md`](../../docs/CSM-OPN-OPL.md)。

每份产物都是一对 `.vgm` + `.csv`：CSV 是**应然寄存器值**（每个 F0 周期一条 CSM 记录），
`--check` 用它作基线。`.wav` 是 ymfm 渲染的试听。

## 文件

| 文件 | 芯片 | 内容 |
|---|---|---|
| `opn_vowels` | YM2203 | `a i u e o`，F0 = 110 Hz，每元音 400 ms；4 条正弦 = 4 个共振峰，共振峰吸附到 F0 谐波 |
| `opn_a` | YM2203 | 单音 `a`（吸附版），用来和下一份对照 |
| `opn_a_nosnap` | YM2203 | 同上但 `--no-snap`，共振峰留在 730/1090 Hz。对照用：F1 旁瓣（660 Hz）从 −56 dB 抬到 −28 dB |
| `opn_vowel_music` | YM2203 | `a` + ch1 上叠 440 Hz 长音，验证 CSM 只占 ch3 |
| `opl_vowels` | YM3812 | `a i u`，9 条正弦（只用到 4 条），全片 CSM |

## 两条路径的关键差别

- **YM2203**：CSM 只占 ch3，ch1/ch2 还能放音乐 —— 唯一能"语音 + BGM 共存"的方案。4 条正弦。
- **YM3812**：CSM 触发全片 9 通道，换来 9 条正弦，但整颗芯片只能服务语音。
  且必须 `0x20` bit4（KSR=1）才在 ymfm / 真机上出声；libvgm 的 fmopl 根本不驱动 OPL 定时器。

## 重新生成与回归

```bash
ninja -C cli/build csm2203

# 逐份重出（--check 会跑 SpeechCheck，全 PASS 才算好）
./cli/build/csm2203.exe --chip opn --say a,i,u,e,o --f0 110 --check -o out/csm-opn/opn_vowels.vgm
./cli/build/csm2203.exe --chip opn --say a --check                  -o out/csm-opn/opn_a.vgm
./cli/build/csm2203.exe --chip opn --say a --no-snap --check        -o out/csm-opn/opn_a_nosnap.vgm
./cli/build/csm2203.exe --chip opn --say a --music --check          -o out/csm-opn/opn_vowel_music.vgm
./cli/build/csm2203.exe --chip opl --say a,i,u --check              -o out/csm-opn/opl_vowels.vgm

# 全套回归（生成 + 自检 + 双核比对）
bash cli/tools/csm-opn-check.sh
```

`--crosscheck` 会两套核各渲一份：YM2203 逐段最强谐波必须一致（ymfm vs libvgm），
YM3812 必须"ymfm 出声 / libvgm 静音"。后者是"libvgm 不给 OPL 定时器计时"的直接证据 ——
libvgm 哪天修好了，这条回归会失败并提醒更新文档 §3.2。

实测电平（ymfm 渲染）：`opn_vowels` 峰值 −8.6 dBFS、`opn_vowel_music` −4.2 dBFS、
`opl_vowels` −11.5 dBFS。两芯片的 TL 基准不同（opn=6 / opl=2），原因见文档 §3.4。

## 关于 `.wav`

`.wav` 不入库（`.gitignore` 里 `out/**` 只放行 `.vgm` / `.fui` / `.fur` / `README.md`，
本目录额外放行 `.csv`）。需要试听就按上面的命令重出一份，或者直接跑回归脚本。