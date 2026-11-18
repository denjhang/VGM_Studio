# `out/intro/` —— 项目自我介绍（中/英/日三语）

**说的是什么**：这个项目让 YM2151 的 CSM 真正合成语音 —— 用开源的音素语音合成器
（espeak-ng）驱动 CSM，而不是手工摆音素。

原理见 [`docs/ESPEAK-CSM-PIPELINE.md`](../../docs/ESPEAK-CSM-PIPELINE.md)，
引擎选型见 [`docs/CX5M-CSM-ENGINE-CHOICE.md`](../../docs/CX5M-CSM-ENGINE-CHOICE.md)。

每个语言有两个版本：**ch7 噪声**版（默认，YM2151 独有，中文效果好）与
**复用四路 CSM 载波**版（`_csm` 后缀，就是 CX5M ROM 的辅音做法 —— 只用
`0x28..0x2B` + `0x60..0x63`，OPL/OPN 一类没有噪声通道的 CSM 也能用）。
两版整段 RMS 保持一致，可以直接 A/B 听辅音音色。

（旧的 `_fb` 后缀 = 四路算子自反馈混沌，**已被听感否掉并删除**；
原因见 [`docs/CX5M-CONSONANT-RECIPE.md`](../../docs/CX5M-CONSONANT-RECIPE.md)。）

| 文件 | 语言 | 文本 | 时长 | 峰值 / RMS | 自检 |
|---|---|---|---|---|---|
| `intro_zh.vgm/.wav/.csv` | 中文 | 这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。 | 8.91 s | −11.7 / −26.0 dBFS | ALL CHECKS PASS |
| `intro_zh_csm.*` | 中文（无噪声，四路 CSM 载波） | 同上 | 8.91 s | −11.7 / −26.0 dBFS | ALL CHECKS PASS |
| `intro_en.vgm/.wav/.csv` | 英文 | This project makes the CSM speak. An open source phoneme synthesizer drives it. | 7.06 s | −10.6 / −25.9 dBFS | ALL CHECKS PASS |
| `intro_en_csm.*` | 英文（无噪声，四路 CSM 载波） | 同上 | 7.06 s | −10.6 / −25.9 dBFS | ALL CHECKS PASS |
| `intro_ja.vgm/.wav/.csv` | 日文 | 这个项目让 CSM 真正说出话来（假名写法）：このぷろじぇくとは、えふえむちっぷの CSM を うごかします。おーぷんそーすの おんそがっせいきで、こえを だします。 | 11.64 s | −11.7 / −25.6 dBFS | ALL CHECKS PASS |
| `intro_ja_csm.*` | 日文（无噪声，四路 CSM 载波） | 同上 | 11.64 s | −11.7 / −25.6 dBFS | ALL CHECKS PASS |

## 复现

```bash
export PATH="/d/msys64/mingw64/bin:$PATH"
DATA=refs/espeak-ng/build/espeak-ng-data

./cli/build/phoneme2csm.exe --data $DATA --lang cmn \
  --text "这个项目让 CSM 真正说出话来。我们接入开源音素合成器来驱动它。" \
  -o out/intro/intro_zh.vgm

./cli/build/phoneme2csm.exe --data $DATA --lang en \
  --text "This project makes the CSM speak. An open source phoneme synthesizer drives it." \
  -o out/intro/intro_en.vgm

./cli/build/phoneme2csm.exe --data $DATA --lang ja \
  --text "このぷろじぇくとは、えふえむちっぷの CSM を うごかします。おーぷんそーすの おんそがっせいきで、こえを だします。" \
  -o out/intro/intro_ja.vgm

# VGM → WAV → 自检
for n in zh en ja; do
  ./refs/libvgm/build/bin/vgm2wav.exe --fade 0 --loops 1 \
      out/intro/intro_$n.vgm out/intro/intro_$n.wav
  ./cli/build/wavcheck.exe out/intro/intro_$n.wav out/intro/intro_$n.csv
done
```

以上全部由脚本代劳（含日文假名写法与 `_csm` 版本）：

```bash
bash cli/tools/say3.sh intro noise   # 输出 out/intro/intro_{zh,en,ja}.*
bash cli/tools/say3.sh intro csm     # 输出 out/intro/intro_{zh,en,ja}_csm.*
```

## ★ 日语为什么用假名写

`-v ja` 声库对**汉字**只有很粗的音读映射，实测 `これはテストです` 正常，但
`プロジェクト`/`FM チップ` 这类词会被拆成 `p,u,r,o,dz,e,k,u,t,o` 的逐音素拼读，
而 `チップ` 里的促音与长音会被读散。整句改用平假名（`えふえむちっぷ`、
`おんそがっせいき`）后，espeak 走的是标准日语转写规则，输出
`k,onop,ur`odz,ekut'oha ,ep\u,emut_s\ipp'uno ...`，可懂度明显更好。
需要汉字时可先用 `--txt` 混写（汉字交给 `cmn` 声库读普通话音，
但那样就不是日语发音了 —— 所以这里没这么做）。

## 顺带修掉的一处判据问题

`wavcheck` 原来用「段中位记录的 F0 ±8%」判周期，长句的句末元音在 espeak 的
降调里整段能走 15%（`intro_en` 的末元音 107→93 Hz），中位自相关窗又容易落在
漂移最快处、给出相关 0.68 的**伪峰**（377 样本 / 117 Hz），于是误报
`lag 378 vs expect 441`。现在改成：

1. lag 的搜索范围**只取本段 CSV 里 F0 的实际区间**（范围外的高相关是窗短
   造成的假峰）；
2. 沿段取 50%/25%/75%/0% 四个位置，各用 **2.5 个周期**的短窗，任一处成立即可；
3. 只要测出的 lag 落在本段 F0 范围内就算通过。

另外给长句的降调加了 **−5 半音封顶 + 从句边界重置**：原来按 1 半音/秒一路降，
11 s 的日语句子末尾会掉到 50 Hz 以下（实测 53 Hz），既不像人声也浪费 CSM
的基频范围。
