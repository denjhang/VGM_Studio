// SPDX-License-Identifier: GPL-2.0-or-later
// Load instruments or a step project using the same DivEngine as Furnace.
// Pitch, macros, envelopes, chip rendering and export all belong to Furnace.
#include "engine/engine.h"
#include "engine/winStuff.h"
#include "ta-log.h"
#include "utfutils.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <fstream>
#include <memory>
#include <map>
#include <set>
#include <nlohmann/json.hpp>

namespace {
namespace taxonomy {
#include "taxonomy.h"
}
constexpr int sampleRate = 44100;
constexpr int blockSize = 512;
using Json = nlohmann::json;
DivEngine engine;  // large object, like the tracker keep it off the stack
std::wstring scratch;

// preInit opens a log and can create a config file. Avoid reading/writing the
// desktop tracker's preferences, including with concurrent browser sessions.
struct RenderSession {
    RenderSession() {
        wchar_t tmp[MAX_PATH + 1];
        const auto n = GetTempPathW(MAX_PATH, tmp);
        if (n == 0 || n >= MAX_PATH) throw std::runtime_error("temp path unavailable");
        scratch = std::wstring(tmp) + L"VGMStudio-Furnace-" +
                  std::to_wstring(GetCurrentProcessId()) + L"-" +
                  std::to_wstring(GetTickCount64());
        if (!CreateDirectoryW(scratch.c_str(), nullptr))
            throw std::runtime_error("cannot create preview directory");
        initLog(stderr);
        logLevel = LOGLEVEL_ERROR;
        engine.preInit(true);
    }
    ~RenderSession() {
        if (started) engine.quit(false);
        finishLogFile();
        DeleteFileW((scratch + L"\\furnace.cfg").c_str());
        DeleteFileW((scratch + L"\\furnace.log").c_str());
        RemoveDirectoryW(scratch.c_str());
    }
    bool started = false;
};

int numeric(const wchar_t* arg, int low, int high) {
    wchar_t* end;
    long n = std::wcstol(arg, &end, 10);
    if (*end || end == arg || n < low || n > high)
        throw std::runtime_error("argument outside allowed range");
    return static_cast<int>(n);
}

void render(std::vector<int16_t>& pcm, int remaining) {
    float l[blockSize], r[blockSize];
    float* channels[] = {l, r};
    while (remaining > 0) {
        const int frames = std::min(remaining, blockSize);
        engine.nextBuf(nullptr, channels, 0, 2, frames);
        for (int i = 0; i < frames; ++i) {
            for (auto channel : channels) {
                float v = std::max(-1.0f, std::min(1.0f, channel[i]));
                pcm.push_back(static_cast<int16_t>(std::lround(v * 32767.0f)));
            }
        }
        remaining -= frames;
    }
}

void writeWav(const wchar_t* path, const std::vector<int16_t>& pcm) {
    // Windows is little endian. PCM16 stereo interleaved, no normalization.
    const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2);
    const uint32_t header[] = {
        0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00020001,
        sampleRate, sampleRate * 4, 0x00100004, 0x61746164, bytes
    };
    FILE* f = _wfopen(path, L"wb");
    if (!f) throw std::runtime_error("cannot create WAV");
    const bool complete = std::fwrite(header, sizeof(header), 1, f) == 1 &&
                          std::fwrite(pcm.data(), 1, bytes, f) == bytes;
    if (std::fclose(f) || !complete) throw std::runtime_error("WAV write failed");
}

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void writeBytes(const wchar_t* path, const void* data, size_t length) {
    FILE* f = _wfopen(path, L"wb");
    check(f != nullptr, "cannot create output");
    bool written = std::fwrite(data, 1, length, f) == length;
    check(!std::fclose(f) && written, "file write failed");
}

void save(const wchar_t* path, SafeWriter* buf) {
    check(buf != nullptr, engine.getLastError());
    auto release = [](SafeWriter* x) { x->finish(); delete x; };
    std::unique_ptr<SafeWriter, decltype(release)> owned(buf, release);
    writeBytes(path, buf->getFinalBuf(), buf->size());
}

// dev258 declares these two systems VGM-capable but omits both case
// labels in vgmOps.cpp. Their native drivers produce register writes for
// the same hardware families. Keep native dispatch and the original .fur.
std::string compatibility(DivSystem sys) {
    if (sys == DIV_SYSTEM_5E01)
        return "5E01 原生试听与 FUR 保留扩展。VGM 使用 NES 兼容写出，扩展波形与噪声可能不同。";
    if (sys == DIV_SYSTEM_SAA1099_NEW)
        return "SAA1099 软件计时器由原生引擎驱动，VGM 使用标准 SAA1099 寄存器。";
    return "";
}

template<size_t N> Json labelTable(const taxonomy::Label (&labels)[N]) {
    Json items = Json::array();
    for (const auto& label : labels)
        items.push_back({{"id",label.id}, {"name",label.name}, {"key",label.key}});
    return items;
}

template<size_t N> const char* labelOf(const taxonomy::Label (&labels)[N], int id) {
    for (const auto& label : labels) if (label.id == id) return label.name;
    return "";
}

std::vector<int> formatIds(unsigned mask) {
    std::vector<int> result;
    for (const auto& f : taxonomy::formats) if (mask & (1u << f.id)) result.push_back(f.id);
    return result;
}

unsigned sampleMask(DivSystem sys) {
    // The conversion cache mask is not always the set of playable encodings.
    // ymz280b.cpp consumes original 8/16-bit PCM as well as YMZ ADPCM.
    // vb.cpp offers wave/noise only, despite the cache's unused 8-bit bit.
    unsigned mask = engine.getSystemDef(sys)->sampleFormatMask;
    if (sys == DIV_SYSTEM_YMZ280B)
        mask |= (1u << DIV_SAMPLE_DEPTH_8BIT) | (1u << DIV_SAMPLE_DEPTH_16BIT);
    if (sys == DIV_SYSTEM_VBOY) mask = 0;
    return mask;
}

const char* multiPCM12Warning =
    "MultiPCM 的 12 位音频可在 Furnace 中试听。本机 libvgm 回放此编码会静音，可选 8 位 PCM。";

void systems(const wchar_t* path) {
    Json list = Json::array();
    for (int n=1; n<DIV_SYSTEM_MAX; ++n) {
        auto sys = static_cast<DivSystem>(n);
        auto def = engine.getSystemDef(sys);
        if (!def || def->isCompound || !def->id || !engine.minVGMVersion(sys)) continue;
        Json ch = Json::array();
        std::set<int> channelTypes, instrumentTypes;
        // DivSampleDepth is a sparse enum. A mask bit is a format ID, not
        // the number of sample bits. Do not include the engine's mix format.
        const auto sampleFormats = formatIds(sampleMask(sys));
        for (int i=0; i<def->channels; ++i) {
            auto c = def->getChanDef(i);
            channelTypes.insert(c.type);
            for (auto type : c.insType) if (type != DIV_INS_NULL) instrumentTypes.insert(type);
            ch.push_back({{"name", c.name}, {"short", c.shortName}, {"type", c.type},
                          {"instrument", c.insType[0]}, {"alternate", c.insType[1]},
                          {"typeName", labelOf(taxonomy::channels, c.type)},
                          {"instrumentName", labelOf(taxonomy::instruments, c.insType[0])},
                          {"alternateName", labelOf(taxonomy::instruments, c.insType[1])},
                          {"auxiliary", bool(c.flags & DIV_CHFLAG_AUXILIARY)},
                          {"hasVolume", !(c.flags & DIV_CHFLAG_NO_VOLUME)},
                          {"flags", c.flags}});
        }
        std::vector<std::string> capabilities;
        if (def->isFM || channelTypes.count(DIV_CH_FM)) capabilities.push_back("FM");
        if (channelTypes.count(DIV_CH_PULSE) || (!def->waveHeight && channelTypes.count(DIV_CH_WAVE)))
            capabilities.push_back("PSG");
        if (def->waveHeight) capabilities.push_back("Wave");
        if (channelTypes.count(DIV_CH_PCM) || !sampleFormats.empty()) capabilities.push_back("PCM");
        if (channelTypes.count(DIV_CH_NOISE)) capabilities.push_back("Noise");
        if (channelTypes.count(DIV_CH_TIMER)) capabilities.push_back("Timer");
        list.push_back({{"id", def->id}, {"name", def->name}, {"vgmVersion", def->vgmVersion},
                        {"key", taxonomy::systemKey(sys)}, {"description", def->description ? def->description : ""},
                        {"isSTD", def->isSTD}, {"channelTypes",channelTypes},
                        {"instrumentTypes",instrumentTypes}, {"sampleFormats",sampleFormats},
                        {"renderFormats",formatIds(def->sampleFormatMask)},
                        {"sampleCompatibility",sys == DIV_SYSTEM_MULTIPCM
                            ? Json{{"14", multiPCM12Warning}} : Json::object()},
                        {"capabilities",capabilities}, {"hasWavetable",def->waveHeight != 0},
                        {"waveMax",int(def->waveHeight)-1},
                        {"variableWaveWidth",def->waveHeight != 0 && def->waveWidth == 0},
                        {"hasPCMChannel",channelTypes.count(DIV_CH_PCM) != 0},
                        {"hasSampleInstrument",instrumentTypes.count(DIV_INS_AMIGA) != 0},
                        {"vgmCompatibility", compatibility(sys)},
                        {"isFM", def->isFM}, {"waveWidth", def->waveWidth},
                        {"waveHeight", def->waveHeight}, {"sampleFormatMask", def->sampleFormatMask},
                        {"minChans", def->minChans}, {"maxChans", def->maxChans},
                        {"channels", ch}});
    }
    std::string data = Json{{"systems", list}, {"version", DIV_VERSION},
                            {"instrumentTypes",labelTable(taxonomy::instruments)},
                            {"channelTypes",labelTable(taxonomy::channels)},
                            {"sampleFormats",labelTable(taxonomy::formats)},
                            {"nullInstrument", DIV_INS_NULL}}.dump(2);
    writeBytes(path, data.data(), data.size());
}

DivSystem getSys(int id) {
    check(id > 0 && id <= 65535, "bad system id");
    DivSystem sys = engine.systemFromFileFur(id);
    auto def = engine.getSystemDef(sys);
    check(def && !def->isCompound && engine.minVGMVersion(sys), "unsupported VGM system");
    return sys;
}

// The upstream exporter silently skips extra instances after filling the
// header's shared slots. Extended and drum configurations share those slots.
DivSystem family(DivSystem sys) {
    switch (sys) {
        case DIV_SYSTEM_YM2610_FULL_EXT: case DIV_SYSTEM_YM2610B_EXT:
        case DIV_SYSTEM_YM2610_CSM: case DIV_SYSTEM_YM2610B_CSM:
        case DIV_SYSTEM_YM2610B: return DIV_SYSTEM_YM2610_FULL;
        case DIV_SYSTEM_YM2612_EXT: case DIV_SYSTEM_YM2612_DUALPCM:
        case DIV_SYSTEM_YM2612_DUALPCM_EXT: case DIV_SYSTEM_YM2612_CSM: return DIV_SYSTEM_YM2612;
        case DIV_SYSTEM_YM2203_EXT: case DIV_SYSTEM_YM2203_CSM: return DIV_SYSTEM_YM2203;
        case DIV_SYSTEM_YM2608_EXT: case DIV_SYSTEM_YM2608_CSM: return DIV_SYSTEM_YM2608;
        case DIV_SYSTEM_OPLL_DRUMS: case DIV_SYSTEM_VRC7: return DIV_SYSTEM_OPLL;
        case DIV_SYSTEM_OPL_DRUMS: return DIV_SYSTEM_OPL;
        case DIV_SYSTEM_OPL2_DRUMS: return DIV_SYSTEM_OPL2;
        case DIV_SYSTEM_OPL3_DRUMS: return DIV_SYSTEM_OPL3;
        case DIV_SYSTEM_OPL4_DRUMS: return DIV_SYSTEM_OPL4;
        case DIV_SYSTEM_Y8950_DRUMS: return DIV_SYSTEM_Y8950;
        case DIV_SYSTEM_SAA1099_NEW: return DIV_SYSTEM_SAA1099;
        case DIV_SYSTEM_5E01: return DIV_SYSTEM_NES;
        case DIV_SYSTEM_SCC_PLUS: return DIV_SYSTEM_SCC;
        case DIV_SYSTEM_AY8930: return DIV_SYSTEM_AY8910;
        case DIV_SYSTEM_OPZ: return DIV_SYSTEM_YM2151;
        case DIV_SYSTEM_C219: return DIV_SYSTEM_C140;
        case DIV_SYSTEM_T6W28: return DIV_SYSTEM_SMS;
        default: return sys;
    }
}

int startEngine(RenderSession& session, const std::vector<int>& systems, double hz) {
    check(!systems.empty() && systems.size() <= DIV_MAX_CHIPS, "invalid number of chips");
    DivConfig preset;
    int channels = 0;
    int version = 0x171;
    std::map<DivSystem,int> instances;
    for (size_t i=0; i<systems.size(); ++i) {
        const auto chip = getSys(systems[i]);
        const int cost = chip == DIV_SYSTEM_T6W28 || chip == DIV_SYSTEM_QSOUND ? 2 : 1;
        instances[family(chip)] += cost;
        check(instances[family(chip)] <= 2, "VGM 同一芯片族实例过多，导出会丢失声部");
        channels += engine.getChannelCount(chip);
        preset.set("id" + std::to_string(i), systems[i]);
        version = std::max(version, engine.minVGMVersion(chip));
    }
    check(channels > 0 && channels <= DIV_MAX_CHANS, "project exceeds Furnace channel limit");
    preset.set("tickRate", hz);
    engine.setConf("initialSys2", preset.toBase64());
    engine.setConf("audioRate", sampleRate);
    engine.setConf("audioBufSize", blockSize);
    engine.setAudio(DIV_AUDIO_DUMMY);
    check(engine.init(), "Furnace initialization failed");
    session.started = true;
    check(engine.song.systemLen == static_cast<int>(systems.size()) &&
          engine.song.chans == channels, "Furnace system mismatch");
    return version;
}

DivInstrument* loadVoice(const std::string& path) {
    auto voices = engine.instrumentFromFile(path.c_str(), true);
    if (voices.size() != 1) {
        for (auto voice : voices) delete voice;
        throw std::runtime_error("expected a single Furnace instrument");
    }
    return voices[0];
}

int defaultVoice(int channel) {
    check(channel >= 0 && channel < engine.song.chans, "invalid channel");
    const int i = engine.addInstrument(channel);
    check(i >= 0, "instrument allocation failed");
    if (engine.getChannelType(channel) == DIV_CH_PCM && engine.song.sampleLen > 0)
        engine.song.ins[i]->amiga.initSample = 0;
    return i;
}

void addWave(const std::vector<int>& data, int height) {
    check(!data.empty() && data.size() <= 256, "wave must have between 1 and 256 points");
    for (int val : data) check(val>=0 && val<=255, "wavetable point out of range");
    const int peak = *std::max_element(data.begin(), data.end());
    if (height == 0) {
        for (int i=0; i<engine.song.systemLen; ++i) {
            const auto def = engine.getSystemDef(engine.song.system[i]);
            if (def->waveWidth == data.size() && def->waveHeight > peak) {
                height = def->waveHeight;
                break;
            }
        }
        if (!height) height = std::max(2, peak + 1);
    }
    check(height >= 2 && height <= 256 && height > peak, "invalid wavetable height");
    auto wave = new DivWavetable;
    wave->len = static_cast<int>(data.size());
    wave->max = height - 1;
    std::copy(data.begin(), data.end(), wave->data);
    check(engine.addWavePtr(wave) >= 0, "wavetable allocation failed");
}

// An empty PCM instrument references sample 0. Supply a short, decaying
// calibration tone only if there are no sample assets anywhere in the song.
bool ensurePCM(int channel, int format=-1) {
    if (engine.song.sampleLen || engine.getChannelType(channel) != DIV_CH_PCM)
        return false;
    std::unique_ptr<DivSample> sample(new DivSample);
    sample->name = "VGM Studio PCM reference";
    sample->centerRate = sample->legacyRate = 8372;
    constexpr int count = 4096;
    check(sample->init(count), "cannot allocate PCM reference");
    for (int i=0; i<count; ++i) {
        const double phase = 6.283185307179586 * i / 32;
        const double env = std::min(1.0, i / 24.0) * std::exp(-5.0 * i / count);
        sample->data16[i] = std::lround(15000 * env * (std::sin(phase) + 0.23 * std::sin(phase * 2)));
    }
    if (format != -1) sample->convert(static_cast<DivSampleDepth>(format), engine.getSampleFormatMask());
    check(engine.addSamplePtr(sample.release()) >= 0, "cannot add PCM reference");
    return true;
}

void project(RenderSession& session, int argc, wchar_t** argv) {
    std::ifstream input(argv[2], std::ios::binary);
    check(input.good(), "cannot read project");
    Json p = Json::parse(input);
    const double bpm = p.value("bpm", 120.0);
    const int spb = p.value("stepsPerBeat", 4);
    const int length = p.value("length", 16);
    check(bpm >= 10 && bpm <= 999 && spb >= 1 && spb <= 32 &&
          length > 0 && length <= DIV_MAX_ROWS, "tempo or length out of range");
    const double stepSeconds = 60.0 / (bpm * spb);
    check(stepSeconds * length <= 300, "preview exceeds 5 minutes");
    // Pick an integral tracker speed close to 60 Hz while preserving exact BPM.
    const int speed = std::max(1, static_cast<int>(std::lround(stepSeconds * 60)));
    const int version = startEngine(session, p.at("systems").get<std::vector<int>>(), speed / stepSeconds);
    auto& song = *engine.curSubSong;
    song.patLen = length;
    song.hilightA = spb;
    song.hilightB = spb * 4;
    song.speeds.len = 1;
    song.speeds.val[0] = speed;
    engine.song.name = p.value("name", "VGM Studio");
    engine.song.author = p.value("author", "");
    for (auto& wave : p["waves"]) addWave(wave.get<std::vector<int>>(), p.value("waveHeight", 0));
    int format = p.value("sampleFormat", -1);
    unsigned playable = 0;
    for (int i=0; i<engine.song.systemLen; ++i) playable |= sampleMask(engine.song.system[i]);
    check(format==-1 || (format >= 0 && format < DIV_SAMPLE_DEPTH_MAX && (playable & (1u << format))),
          "sample format unavailable on selected chips");
    for (auto& path : p["samples"]) {
        auto assets = engine.sampleFromFile(path.get<std::string>().c_str());
        check(!assets.empty(), "cannot read sample");
        for (auto sample : assets) {
            if (format != -1 && format != sample->depth)
                sample->convert(static_cast<DivSampleDepth>(format), engine.getSampleFormatMask());
            check(engine.addSamplePtr(sample) >= 0, "sample allocation failed");
        }
    }
    for (auto& path : p["instruments"])
        check(engine.addInstrumentPtr(loadVoice(path.get<std::string>())) >= 0, "too many instruments");
    engine.renderSamplesP();
    const int count = engine.song.insLen;
    std::string warnings;
    std::map<int,int> defaults;
    std::vector<int> ends(engine.song.chans);
    auto& notes = p.at("notes");
    check(notes.is_array() && notes.size() <= size_t(length * engine.song.chans), "bad note count");
    std::sort(notes.begin(), notes.end(), [](const Json& a, const Json& b) { return a.at("step") < b.at("step"); });
    for (auto& n : notes) {
        int ch = n.at("channel"), row = n.at("step"), note = n.at("midi");
        int dur = n.value("duration", 1), ins = n.value("instrument", -1);
        double volume = n.value("volume", 1.0);
        check(ch >= 0 && ch < engine.song.chans && row >= 0 && row < length &&
              dur > 0 && dur <= length - row && note >= 0 && note <= 127 &&
              volume >= 0 && volume <= 1 && ins >= -1 && ins < count, "bad note");
        check(row >= ends[ch], "overlapping notes on a monophonic channel");
        ends[ch] = row + dur;
        if (ensurePCM(ch,format))
            warnings += "PCM 通道没有采样，使用内置校准音。可导入自己的采样替换。\n";
        if (ins == -1) {
            if (!defaults.count(ch)) defaults[ch] = defaultVoice(ch);
            ins = defaults.at(ch);
        }
        auto pat = song.pat[ch].getPattern(0, true);
        pat->newData[row][DIV_PAT_NOTE] = note + 48;
        pat->newData[row][DIV_PAT_INS] = ins;
        pat->newData[row][DIV_PAT_VOL] = std::lround(engine.getMaxVolumeChan(ch) * volume);
        if (row + dur < length) pat->newData[row + dur][DIV_PAT_NOTE] = DIV_NOTE_OFF;
    }
    engine.calcSongTimestamps();
    if (argc == 6) save(argv[5], engine.saveFur());
    check(engine.play(), "playback failed");
    std::vector<int16_t> pcm;
    render(pcm, std::lround(stepSeconds * length * sampleRate));
    engine.stop();
    writeWav(argv[3], pcm);
    auto& native = engine.song;
    const std::vector<DivSystem> originals(native.system, native.system + native.systemLen);
    for (int i=0; i<native.systemLen; ++i) {
        const auto message = compatibility(native.system[i]);
        if (!message.empty()) warnings += message + "\n";
        if (native.system[i] == DIV_SYSTEM_MULTIPCM &&
            std::any_of(native.sample.begin(), native.sample.end(), [](const DivSample* sample) {
                return sample->depth == DIV_SAMPLE_DEPTH_12BIT;
            })) warnings += std::string(multiPCM12Warning) + "\n";
        if (native.system[i] == DIV_SYSTEM_5E01) native.system[i] = DIV_SYSTEM_NES;
        if (native.system[i] == DIV_SYSTEM_SAA1099_NEW) native.system[i] = DIV_SYSTEM_SAA1099;
    }
    SafeWriter* vgm = engine.saveVGM(nullptr, p.value("loop", false), version);
    std::copy(originals.begin(), originals.end(), native.system);
    save(argv[4], vgm);
    std::fprintf(stdout, "%s\n", Json{{"warnings",warnings+engine.getWarnings()},{"vgmVersion", version},
                 {"ticksPerStep",speed},{"tickRate",song.hz}}.dump().c_str());
}

int preferredSystem(DivInstrumentType type) {
    if (type == DIV_INS_OPM) return engine.systemToFileFur(DIV_SYSTEM_YM2151);
    if (type == DIV_INS_OPLL) return engine.systemToFileFur(DIV_SYSTEM_OPLL);
    for (int n=1; n<DIV_SYSTEM_MAX; ++n) {
        auto def = engine.getSystemDef(static_cast<DivSystem>(n));
        if (!def || def->isCompound || !def->id || !def->vgmVersion) continue;
        int c = 0;
        if (def->getChanDef(c).insType[0] == type) return def->id;
    }
    throw std::runtime_error("supply system ID and channel to audition this instrument");
}
}  // namespace

// Replaces only the Windows app-data path provider in this private build.
String getWinConfigPath() { return utf16To8(scratch.c_str()); }
void reportError(String message) { std::fprintf(stderr, "%s\n", message.c_str()); }

int wmain(int argc, wchar_t** argv) {
    if (argc < 3 || argc > 8) {
        std::fprintf(stderr, "usage: furnace-preview input.fui out.wav [note=60] [holdMs=700] [tickRate=60] [chip] [channel]\n"
                             "       furnace-preview systems out.json\n"
                             "       furnace-preview default chip channel out.fui\n"
                             "       furnace-preview project song.json out.wav out.vgm [out.fur]\n");
        return 2;
    }
    try {
        RenderSession session;
        const std::wstring mode(argv[1]);
        if (mode == L"systems" && argc == 3) { systems(argv[2]); return 0; }
        if (mode == L"default" && argc == 5) {
            startEngine(session, {numeric(argv[2],1,65535)}, 60);
            int index = defaultVoice(numeric(argv[3],0,DIV_MAX_CHANS-1));
            check(engine.song.ins[index]->save(utf16To8(argv[4]).c_str()), "cannot save .fui");
            return 0;
        }
        if (mode == L"project" && (argc == 5 || argc == 6)) {
            project(session, argc, argv);
            return 0;
        }
        const int note = argc > 3 ? numeric(argv[3], 0, 127) : 60;
        const int hold = argc > 4 ? numeric(argv[4], 1, 10000) : 700;
        const int hz = argc > 5 ? numeric(argv[5], 1, 999) : 60;
        const int ch = argc > 7 ? numeric(argv[7],0,DIV_MAX_CHANS-1) : 0;
        std::unique_ptr<DivInstrument> voice(loadVoice(utf16To8(argv[1])));
        const int chip = argc > 6 ? numeric(argv[6],1,65535) : preferredSystem(voice->type);
        startEngine(session, {chip}, hz);
        check(ch < engine.song.chans, "bad channel");
        check(engine.addInstrumentPtr(voice.release()) == 1, "instrument allocation failed");
        ensurePCM(ch);
        engine.renderSamplesP();

        std::vector<int16_t> pcm;
        // Match the native MIDI input offset (engine/playback.cpp).
        engine.noteOn(ch, 0, note - 12 + 60);
        render(pcm, (hold * sampleRate + 500) / 1000);
        engine.noteOff(ch);
        render(pcm, sampleRate / 2);
        writeWav(argv[2], pcm);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Furnace preview: %s\n", error.what());
        return 1;
    }
}
