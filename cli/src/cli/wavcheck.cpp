// wavcheck —— CSM 语音 WAV 的自动验收（命令行外壳）。
//
// 判据全部在 SpeechCheck.cpp 里（txt2vgm --check 也调同一份代码），
// 这里只负责读文件、打印报告、按失败数设退出码。
//
// 用法：
//   wavcheck out/speech/v3/noise/zh_nihaoshijie.wav out/speech/v3/noise/zh_nihaoshijie.csv

#include <cstdio>
#include <string>

#include "SpeechCheck.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: wavcheck <file.wav> <file.csv>\n");
        return 1;
    }

    speech::Wav w;
    std::string err;
    if (!speech::ReadWav(argv[1], &w, &err)) {
        std::printf("FAIL  wav read: %s\n", err.c_str());
        return 1;
    }
    std::vector<speech::CsvRow> rows = speech::ReadCsv(argv[2]);
    if (rows.empty()) {
        std::printf("FAIL  csv is empty or unreadable: %s\n", argv[2]);
        return 1;
    }

    std::printf("wav      = %s\n", argv[1]);
    std::printf("csv      = %s\n", argv[2]);
    const speech::CheckResult r = speech::RunChecks(w, rows);
    std::fputs(r.report.c_str(), stdout);
    return r.failures ? 1 : 0;
}
