// Utf8Path.h —— 用 UTF-8 字符串打开文件（Windows 上必须走宽字符 API）。
//
// 为什么需要：Windows 的 fopen 把路径当 **ANSI 代码页**（中文系统上是 GBK）。
// 我们内部一律是 UTF-8，直接 fopen("out/你好世界.vgm") 会把 UTF-8 字节当 GBK
// 解释，于是 NTFS 上真的存成"浣犲ソ涓栫晫.vgm"（文件名本身坏掉，不是显示问题）。
// 用 MultiByteToWideChar(CP_UTF8) + _wfopen 才能拿到正确的名字。
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>   // CommandLineToArgvW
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

// main 的 argv 在 Windows 上是 **ANSI 代码页**：从 bash 传 UTF-8 的中文/日文路径
// 会被按 GBK 解一遍，拿到手的字节已经坏了（表现是"文件不存在"）。
// 用 GetCommandLineW + CommandLineToArgvW 重新取宽字符，再转 UTF-8。
inline std::vector<std::string> Args(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv && wargc > 0) {
        out.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; i++) {
            const int need =
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(need > 0 ? need - 1 : 0), '\0');
            if (need > 0)
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, &s[0], need, nullptr, nullptr);
            out.push_back(std::move(s));
        }
        LocalFree(wargv);
        return out;
    }
#else
    (void)argc;
    (void)argv;
#endif
    for (int i = 0; i < argc; i++) out.emplace_back(argv[i]);
    return out;
}

}  // namespace utf8
