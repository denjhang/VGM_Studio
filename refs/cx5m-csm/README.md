# CX5M / YRM-104 CSM 语音资料

2026-11-16 从 `https://cx5m.file-hunter.com/`（原 cx5m.net 镜像）完整抓取。

- `pages/` —— 站点页面原样保存（SHIFT_JIS，用 `iconv -f SHIFT_JIS -t UTF-8` 看）
  - `speech.htm` —— **★ `CALL INIT` / `CALL SAY` 的完整文档 + 音素组合表**
  - `software.htm` —— ROM 下载索引，含"YRM 系列载入基址 4000h、SFG-05 为 0000h"的关键说明
- `rom/` —— 24 个 ROM 全部下载成功，`.zip` 原始包 + 解出的 `.rom` 并存

文档见 `../../docs/CX5M-SPEECH.md`。

注意：`CMP-01.zip` 在 `download.file-hunter.com`，必须带 Referer + UA，否则 405。
