# Furnace 原生引擎

Windows 无界面构建。入口替换 Furnace 自带的命令行播放器，保留上游的
DivEngine、系统表、乐器、调度器、宏执行、芯片仿真、音频混音和 VGM 写出。
通过单独进程调用，避免浏览器同时预览时共享引擎全局状态。每次预览的配置与日志
在独立临时目录中创建，不读取或写入桌面版 Furnace 的用户设置。

## 本机构建

在 VGM Studio 根目录下执行。已验证的 Furnace 源码版本为 dev258，提交
<code>d74e7a01a</code>。构建依赖 Python 3、MSYS2 MinGW64、CMake、Ninja、zlib 与
nlohmann/json。构建目录不进版本库。

~~~powershell
git -C refs/furnace submodule update --init -- extern/adpcm extern/YM2414-LLE extern/fmt
.\furnace-host\build.ps1
$hostExe = ".\furnace-host\build\furnace-preview.exe"
& $hostExe systems furnace-host/build/systems.json
python furnace-host/check.py --all --libvgm --formats
~~~

## 命令

~~~text
furnace-preview systems systems.json
furnace-preview default systemId channel out.fui
furnace-preview in.fui out.wav [note=60] [holdMs=700] [tickRate=60] [systemId] [channel=0]
furnace-preview project song.json out.wav out.vgm [out.fur]
~~~

- 系统 ID 取自引擎的 Furnace 文件编号。系统表按原生定义枚举支持 VGM 的独立系统，含通道类型、主副乐器类型、波形分辨率与最低 VGM 版本。
- 单音预览读取原生乐器，触发音符，松键后保留半秒尾音。OPM、OPLL 可自动选芯片。其他乐器建议指定系统和通道，尤其是复合功能芯片的鼓、波表和采样通道。
- 步进工程是单独的创作输入。导入 VGM 的原始采样轴不会通过此命令重新量化。WAV 是 Furnace 自身混音，VGM 来自其原生导出器，FUR 是未压缩的原生工程。项目命令同时向标准输出写一行 JSON，报告导出警告、实际宏频率、每步 tick 数与 VGM 版本。

## 工程字段

| 字段 | 含义 |
|---|---|
| systems | 文件编号数组，按顺序合并通道，最多 32 个系统、128 个通道 |
| bpm、stepsPerBeat、length | 每分钟拍数 10–999，每拍步数 1–32，单个 pattern 长度 1–256 步，最长 5 分钟 |
| loop | 是否写入 VGM 循环，默认关闭 |
| name、author | 曲目元数据 |
| instruments | 本地 .fui 路径数组，支持随乐器附带的资源 |
| waves | 波表数组，每个波表为 1–256 个 0–255 整数 |
| waveHeight | 波表电平级数，省略则按所选芯片和波表长度确定。最大幅度值是级数减一 |
| samples | 本地 WAV 等音频文件路径数组 |
| sampleFormat | 输入采样的目标编码 ID。默认 -1 保留读取深度并由驱动转换，显式选择时调用 Furnace 的 DivSample::convert |
| notes | 每项含 channel、step、duration、midi、volume、instrument。通道和步号从零开始。时长按步计，同一通道不能重叠。音号 0–127，音量 0–1，乐器索引从零开始，省略或 -1 时由引擎按通道选默认乐器 |

用最接近 60 Hz 的整数每步 tick 数和相应的芯片驱动频率表达指定的速度。
波表和 PCM 通道需要相应资源，定时器、部分鼓组和扩展模式也需要配套的芯片设置。
没有任何采样且用到 PCM 通道时，引擎会创建一条衰减校准音作为 0 号采样，
写入 FUR 和 VGM，并在工程渲染报告中提示。单一默认乐器不能保证每个通道都出声。
各系统能否混用还取决于 VGM 对重复芯片和同族变体的限制。超出同族实例容量时，
命令会拒绝导出，避免丢掉声部。程序直接读写本机文件，将它作为服务端子进程时应由调用方提供受控文件路径。

## 芯片、通道和乐器分类

系统表的分类来自当前构建的源码。taxonomy.py 从 engine 的原生枚举和
gui/guiConst.cpp 的乐器名、采样编码名生成标签表，不依赖 ImGui。
通道参数由 DivSysDef::getChanDef 逐项读取。各芯片的 instrumentTypes 合并了
主乐器和备选乐器，并去掉 DIV_INS_NULL，和 DivSong::recalcChans 的规则一致。
根目录的类型表列出上游整套引擎的 67 个启用乐器类型、16 个采样编码、7 类通道。
61 个 VGM 系统实际使用其中 35 类乐器和 12 个采样编码。枚举值存在空位，按 id 查表。

- channelTypes 对应原生声部类型。capabilities 将可组合的能力分组，供界面筛选。
  部分固定波形通道也叫 Wave，通过 hasWavetable 区分可编辑波表。
  waveWidth 是表长，waveHeight 是离散级数，高度 0 表示不支持可编程波表。
- sampleFormatMask 和 renderFormats 原样表达上游为每颗芯片声明的转换缓存格式。
  sampleFormats 列出实际驱动格式。YMZ280B 直接读取 8 位和 16 位 PCM，
  所以除 YMZ ADPCM 外也列出这两项。Virtual Boy 驱动只有波表和噪声，
  因此不列出缓存声明中的 8 位 PCM。Furnace 混音器保留的 16 位副本不计入芯片能力。
- hasPCMChannel 表示专用 PCM 声部，hasSampleInstrument 表示允许使用 Generic Sample 乐器。
  具备模拟 DAC 播放能力的芯片可能只有主音色和备选音色，没有专门的 PCM 声部。

## 兼容性和回归测试

dev258 公开了 61 种可导出 VGM 的系统配置，含同一芯片的扩展模式和鼓组配置。
每种配置的第一个声道均通过了单音试听、工程渲染、原生 FUR 写出和导出 VGM 的 libvgm 回放测试。
测试检查格式、时长及有效信号，不衡量听感，也不覆盖每种声部组合。省略 --libvgm 可单独验证原生引擎。

- 5E01 是基于 2A03 的虚拟芯片。WAV 和 FUR 保留完整扩展，VGM 使用 NES 的兼容写出，扩展波形、噪声会有差异。
- SAA1099 软件计时模式使用相同硬件的原生寄存器写出。以上两项会在系统表的 vgmCompatibility 字段和渲染报告中标明。
- dev258 的 MultiPCM 寄存器记录存在互斥条件和重复右移，导出的 VGM 会静音。host.cmake 仅在构建目录生成修正副本，原始 Furnace 源码保持不变。用 0、9、27 号声道分别验证了 libvgm 能播放导出结果。
- MultiPCM 选择 12 位 PCM 时，本机 libvgm 的 multipcm.c 在解码分支会提前跳出混音循环，播放静音。Furnace 的原生 WAV 有声。系统表的 sampleCompatibility 和项目渲染报告会提示此限制。默认的 MultiPCM 8 位和 OPL4 的 12 位 PCM 均可在 libvgm 回放。
- 默认驱动及音量基准随仿真器而异。原生 WAV 与 libvgm 回放的响度可能不同。
