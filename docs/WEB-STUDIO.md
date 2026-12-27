# VGM Studio 本地工作台

这版的目标是完成一条可以反复使用的工作流程。选择素材，比较声部，修改音色或音符，试听，保存，重开。界面操作与 Codex 共用本地工程接口。浏览器不用连接外部服务。

## 启动

在本机双击根目录的 [VGM Studio.cmd](../VGM%20Studio.cmd)，访问 [本机工作台](http://127.0.0.1:8732/)。如果由启动器新建服务，保持它的控制台开启，Ctrl+C 停止。再次启动会复用已有服务。开发时可在根目录执行 `python -B web/server.py --open`。

当前工作区在 E 盘，启动器复用这里的 C++ 构建和 MSYS2。新机器需要先按根 README 构建 libvgm 和 CLI，准备 espeak-ng、WAV 转换工具以及 [Furnace 原生后端](../furnace-host/README.md)。首次打开通用事件工程还要用本机 g++ 编译 `web/logtrace.cpp`。这些二进制、第三方子仓库和本地曲库工作版不随 Git 分发。

## 三种工作方式

### 移植

- 默认打开 `01 Arsys Logo`。A 是原始 YM2151，B 是 YM2413。Version 以 v1、v2 等编号显示，✓ 标记当前工作版。历史版本只读，切回工作版即可编辑。只有成品的旧归档使用原曲卷帘，无法还原当年的乐器编辑参数。撤销后继续编辑会丢弃重做分支，但不会复用版本号。工程保留最近 64 个历史状态。
- 首次播放前准备 A 的 8 个声部和 B 的 9 个声部，15 秒以内的曲目在打开时预加载。浏览器可能要求亲自点击 Play。A/B 和 M/S 直接控制 Web Audio 增益，时间常数 4 ms。同速时两组声部共用采样时钟，异速时从当前工程采样位置淡入另一组。切换 Version 或修改音乐需要重新准备音频。双精度时间轴以 44100 Hz 为基准，双芯片立体声浮点缓存约为每分钟 343 MiB。
- 单击声部或上方时间轴，拖出片段循环。M 静音，S 独奏。双击声部或点 Edit instrument 在右栏进入乐器编辑器。拖动轨道列表、右栏、编排和 Pitch FX 的边界调整大小，双击复位。布局按浏览器保存。右侧编号对应当前通道内不同音色。固定预设时，快速选择框会清除该音色的 WAVE 宏，撤销可恢复。
- FM 编辑器参考 Furnace 的 Alternate 布局。包络按 Furnace 的 `drawFMEnv` 绘制，白线表示按键期间的包络，蓝色三角形表示释放，蓝色横纵线标出延音位置。图为归一化示意，实际时间取决于芯片时钟和键位缩放。YM2413 内建预设可通过 Copy to 00 复制到自定义音色。
- YM2413 的 00 号音色使用全芯片共享的八个寄存器。编辑器对同时使用相同 00 参数且没有切换预设宏的声部联动修改这些寄存器，音量和 SUS 仍按通道设置。引擎按编辑后实际的按键与预设切换时间安排寄存器写入。两组不同参数同时占用 00 时会提示冲突声部和采样位置，拒绝保存。松键后可切换音色，仍在衰减的尾音可能受新参数影响。
- 下方钢琴卷帘以源采样数为坐标。双击空白写入，右键删除，拖动音符本体改位置和音高，右缘改长度。Shift 多选，方向键按半音移调。选中音符后可以检查起点、时长和源寄存器。FM9 联动事件随源音移动。单音通道的重叠编辑可能裁短前音或被拒绝。
- 点击 BPM 查看自动估计、其他候选和起拍偏移。可手动校准或恢复自动，手动值按曲目保留在本机浏览器。单独修改工作 BPM 才会改变播放速度，工作速度除以参考值就是变速倍率。量化时优先处理已选音符，其次是选区，最后是当前通道。量化只移动工作版的音符起点和随附的音高曲线，保持原音长，单音通道仍受重叠限制。可以撤销。
- 参考曲直接取各自的 Furnace 工程。已在当前机器给其余 39 首建立独立工作版，源 VGM、旧成品和手调工程均保留。参见[自动配器和响度验证](ALBUM-TUNING.md)。这些候选没有逐首做人工听感验收。
- 曲名下拉中的“打开 VGM / 工程”可打开另一首单颗 YM2151 文件进行移植，也可恢复 ZIP 快照。只从其他芯片识别到寄存器时，选择“打开事件工程”。

### 首曲的网格与音高

`01 Arsys Logo` 的 273 个源分块中有 118 次实际起音。用 YM2151 的 `0x08` 开键边沿估计恒定速度，得到约 131.97 BPM，起拍偏移 322 采样。主声部每拍三等分，自动吸附细分至每拍 12 格，兼顾延迟声部。格线由原点和浮点拍长直接计算，每次落点只取整一次。打开曲目不挪动音符。

选 FM1，点击右侧“查看 G4 · 颤音”或下方“音高 FX”曲线。尾音原先分散在 20 个块，按一次按键显示。起音后约 691 ms 出现颤音，测得约 6.01 Hz、±35.2 音分。FM6 的尾音约 5.01 Hz。每个声部保留各自的深度和延迟。

声部编排和钢琴卷帘里的音符条在颤音进入时变成波浪，平直部分表示没有颤音。波浪疏密和起伏提示速度与深度，缩小时会限制密度以保持可读。精确变化见下方“音高 FX”阶梯曲线。点击波浪仍选中整颗音符。

| 视图 | 判定依据 |
|---|---|
| 基准音高、微调 | 组合 KC 与 KF。把相隔不超过 64 采样的同一批频率写入合成一次观察，保留源文件中的每次写入 |
| 连奏换音 | 没有再次开键，音高突然切到新的稳定平台，保留独立音高与 `attack=false` |
| 颤音 | 连续往返且周期、幅度和中心相对稳定，记录起点、时长、频率和半幅 |
| 滑音 | 多点连续向新音高移动，并在目标处停留。钢琴卷帘绘制方向和目标 |
| 弯音与音高变化 | 回弯或没有稳定落点的明显扫音标为弯音。细微变化和证据不足的变化保留曲线 |

这些是基于寄存器的估计。四拍一组只是标尺显示方式，未推断拍号。起音太少时显示默认值 120，变速曲和存在倍速歧义的曲目需要人工核对。当前分析针对单颗 YM2151 的显式 KC/KF 写入，未还原芯片内部 LFO。效果参数用于查看与选中整音，尚不能单独重写颤音速度、深度。视觉分类不改写已有的移植播放和导出逻辑。

### 通用事件工程

由 libvgm 读取 VGM/VGZ 和设备写入。可查看设备、采样位置、端口、寄存器、值，编排片段、循环和导出 WAV。`.vgmlog.gz` 是带源文件、事件索引和片段列表的压缩 JSON，可以重开。读取限 32 MiB、15 分钟，显示索引限前 100 万次设备写入，原始文件仍保留。部分设备、数据块及其他非寄存器命令不能仅凭表格重建。

通用剪辑是按原版音频切片的，不能据此声称已把所有芯片恢复为独立音符或可重新导出的芯片驱动。当前具有完整逐音符移植路径的是单颗 YM2151 → YM2413。移植版 VGM 继续使用项目原有的 PreviewVgm 写出路径。

### 原创编曲

选“原创编曲”，在音源机架中点芯片名更换，或用“添加”组合芯片。目录从原生 Furnace 枚举通道、主备乐器、波表和采样格式，支持联合筛选。上半区是声部和步进总览，下半区每页 16 步。点击写入，拖动设定延音，右键删除。选择后可输入音高、时长和音量。支持每拍步数、工作 BPM、复制片段和撤销。一个片段目前最多 256 步、128 通道、5 分钟，受芯片组合限制。

每个声部可选一个乐器。FM 家族提供算子参数、包络、算法图和宏，其他乐器提供共享宏和部分专用参数。没有暴露的芯片专用字段尽量保留在原始 FUI 内。含嵌入采样的复杂乐器编辑可能被拒绝。当前界面以一张用户波表和一个 WAV 采样为起点。空 PCM 通道会提示使用校准音。导出可选可重开的 `.vgmc`、Furnace 原生 `.fur`、VGM、WAV。静音状态参与渲染。原创和移植是独立的工程模型。

本机测试覆盖 61 个系统配置的首声道和 12 种实际使用的采样编码，每种编码至少有一个适用系统。不能据此推断任意多芯片组合均能无损导出。5E01 和增强 SAA1099 有兼容导出限制。12 位 MultiPCM 在本机 libvgm 上静音，建议自动或 8 位，原生渲染和 12 位 OPL4 正常。

### 工具箱

目前整合芯片语音、短 WAV 转换、跨芯片移植、VGM 渲染、命令检查、字节往返和从 Furnace 工程提取 FM 乐器。界面会提示具体输入限制。运算在本机进行。

## 数据边界

| 内容 | 位置与形式 |
|---|---|
| 原始文件 | 曲库源 VGM 始终只读。用户新导入文件保存在 `out/studio/u…/` |
| History | `out/studio/<id>/edits.sqlite3` stores one compressed JSON baseline, changed paths per version, the undo cursor and any pending proposal. The old 64-version limit has been removed. A legacy `edits.json.gz` is replaced only after all versions replay successfully. Portable projects still contain `project.json`. |
| 原创 | `out/studio/composition.json.gz` 自动保存最近草稿。多作品请分别导出 `.vgmc` 保留 |
| 自动调音 | `out/studio/<曲号>/candidate.json.gz` 和 `candidate.vgm`，不是源曲 |
| 可重建缓存 | `.work/studio/` 下按源文件、配置、引擎版本分开。导入保存紧凑 JSON.GZ，调用 C++ 时临时解压。试听与通用事件缓存可能占用较多磁盘 |
| 可携带快照 | ZIP 中包括 source.vgm、project.json、音色映射输入、target.vgm。恢复时检查本地映射文件摘要，版本不同会拒绝，避免悄悄换音色 |

41 首原始输入共 3,411,951 字节。已有展开的源 JSON 共 174,100,229 字节，新导入缓存用紧凑输出、去掉重复的 raw 并 gzip 压缩，共 5,960,428 字节。只有原版 VGM 是逐字节找回输入的依据。缓存不计入编辑历史。长期备份请包含 `out/studio/` 与原曲、音色库和手调工程。

## AI 协作接口

本地 HTTP 与 `web/control.py` 只提供工程操作。Codex 在对话里读当前选区、编制提案并提交。页面没有内置云模型，不会自动发送音乐。最后活动的移植视图约每 2.4 秒更新一次选区，可显式指定曲号。多个标签页同时开时用明确的曲号与修订号。

```powershell
python web/control.py selection
python web/control.py summary --id 01
python web/control.py notes --id 01 --channel 1 --range 140685 240929
python web/control.py summary --id 31
python web/control.py notes --id 31 --channel 5 --range 0 44100
python web/control.py voices --id 31 --slot ch5ins3
python web/control.py systems
python web/control.py draft
```

未指定 `--id` 时，脚本跟随网页的曲目与版本选择。指定曲目时默认读取工作版，可用 `--version 2` 查看 v2。写操作读取 JSON 数组，`--revision` 为最近读取的修订号，和音乐版本号分开计数。用户可在 AI Collaboration 试听、采纳或放弃。确认接受后仍可撤销。

```powershell
'[{"op":"gain","channel":5,"steps":-1}]' | python web/control.py propose --id 31 --revision 0 --label "鼓组降低一档"
```

- `GET /api/selection`、`/api/songs`、`/api/song?id=31`、`/api/status?id=31` 读取。音符键用 1 起始的通道号加 0 起始原始索引，如 `1:25`。新增音符用独立 ID。位置用变速前的 `baseStart/baseEnd`。
- `timing` 返回参考 BPM、`beatSamples`、`origin`、主细分 `subdivision` 和精细网格 `fineSubdivision`、拟合误差与候选。置信度是启发式评分。`selection` 返回界面正在用的 `grid` 与 `anchor`，量化使用其原精度作为 `step` 与 `anchor`。
- 合并音符取首块的键，`parts` 列出原始块编号。旧选区中的延续块编号会解析到整音。`pitch` 为已计入移调的基准半音，`curve` 是相对音符开头的采样偏移和相对音高的音分值，`effects` 给出分类和时间。`rateHz` 以未全局变速的时间为准。`GET /api/raw?id=01&ch=1&i=13` 仍可按单独块查看寄存器。
- `POST /api/action?id=31` 接收 `{revision,mode,label,ops}`。mode 可取 propose、accept、reject、commit、undo、redo。修订冲突返回 409。先编译校验再原子写入。一次提交支持多个动作，现有待审提案在新的编辑发生后失效。
- 操作包括 `voice` 指定槽位和 source/target，`note` 修改 start、end、transpose、volume 或 deleted，`add`、`quantize`、`tempo`、`gain`、`candidate`、`reset`。音色可按算子或宏下标提交局部字段。音量 0 到 15，增益正数更响。变速比为 0.25 至 4。
- `GET /api/compose/systems` 列出 Furnace 系统。原创草稿由 `/api/compose/draft` 读写，带修订号。可先用 `POST /api/compose/build` 验证完整工程，再写入。原创声道和步号从 0 开始。原创草稿目前不支持移植工作台的提案队列。
- 服务绑定回环地址，限本机使用。不要把端口公开到网络。只用可信的本地文件。

## 开发回归

```powershell
python -B -m unittest discover -s web -p "test_*.py" -v
node --test web/test_roll.mjs web/test_audio.mjs
python -B cli/tests/studio_test.py -v
cli/build/macro_test.exe
python -B web/tune.py --verify
python -B furnace-host/check.py --all --libvgm --formats
```

测试原生工具时需将 MSYS2 MinGW64 运行库加入 PATH。浏览器静态文件可刷新生效，后端 Python 模块或原生接口更新后应重启工作台。前端借鉴本地 FamiStudio 的 Sequencer 和 PianoRoll 两层视图，芯片与乐器参考本地 Furnace。保留采样事实和编辑意图分离的设计，步进网格仅在原创或明确量化时参与写入。
