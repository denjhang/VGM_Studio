// Utf8Path.h —— 用 UTF-8 字符串打开文件（Windows 上必须走宽字符 API）。
//
// 为什么需要：Windows 的 fopen 把路径当 **ANSI 代码页**（中文系统上是 GBK）。
// 我们内部一律是 UTF-8，直接 fopen("out/你好世界.vgm") 会把 UTF-8 字节当 GBK
// 解释，于是 NTFS 上真的存成"浣犲ソ涓栫晫.vgm"（文件名本身坏掉，不是显示问题）。
// 用 MultiByteToWideChar(CP_UTF8) + _wfopen 才能拿到正确的名字。
#pragma once

#include <cstdio>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace utf8 {

inline std::wstring Widen(const std::string& s) {
#ifdef _WIN32
    if (s.empty()) return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                                        nullptr, 0);
    if (need <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], need);
    return w;
#else
    return std::wstring(s.begin(), s.end());
#endif
}

inline FILE* Fopen(const std::string& path, const char* mode) {
#ifdef _WIN32
    const std::wstring wpath = Widen(path);
    const std::wstring wmode = Widen(mode);
    if (wpath.empty() || wmode.empty()) return nullptr;
    return _wfopen(wpath.c_str(), wmode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

}  // namespace utf8
