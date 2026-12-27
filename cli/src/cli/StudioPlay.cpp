// Audition a single instrument, and build new notes from the same macro timeline.
#include "StudioPlay.h"
#include "FmVoice.h"
#include "MacroEngine.h"
#include "PreviewVgm.h"
#include "VgmRender.h"
#include "ymfm_opm.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

using namespace vgmstudio;
namespace {
constexpr int kRate = 44100;
constexpr int kClock = 3579545;

double Frequency(double key) {
    return 440.0 * std::exp2((std::clamp(key, 0.0, 127.0) - 69.0) / 12.0);
}

MacroExpandOutput Macros(const FuiVoice& v, int ch, int volume, uint32_t start, uint32_t end,
                         int tickRate) {
    MacroExpandInput m;
    m.ch = ch;
    m.opll = v.type == kFuiInsOpll;
    m.opllPreset = v.opllPreset;
    m.baseVol = volume;
    m.startSample = start;
    m.endSample = end;
    m.sampleRate = kRate;
    m.tickRate = tickRate;
    m.alg = v.alg;
    m.fb = v.fb;
    m.fms = v.fms;
    m.ams = v.ams;
    return ExpandMacros(v, m);
}

using Events = std::map<uint32_t, std::vector<RegValue>>;
void Put(Events& e, uint32_t when, int reg, int value) {
    e[when].push_back({static_cast<uint8_t>(reg), static_cast<uint8_t>(value)});
}

// A preview of an OPM patch is independent of any imported song.
Events OpmEvents(const FuiVoice& voice, int key, int tickRate) {
    uint8_t shadow[256]{};
    shadow[0x20] = 0xc0;
    FuiToOpmShadow(voice, shadow, 0);
    Events e;
    int mask = 0;
    Put(e, 0, 0x20, shadow[0x20]);
    Put(e, 0, 0x38, shadow[0x38]);
    for (int i = 0; i < 4; ++i) {
        for (int base = 0x40; base <= 0xe0; base += 0x20) {
            int reg = base + i * 8;
            Put(e, 0, reg, shadow[reg]);
        }
        if (voice.op[i].enable) mask |= 8 << i;
    }
    auto pitch = [&](uint32_t when, double midi) {
        // OPM KC 0 corresponds to C#1. The legacy helper uses C#-1 at 0.
        const auto n = FreqToOpmNote(Frequency(std::clamp(midi, 25.0, 120.0)) / 4.0, 1.0);
        Put(e, when, 0x28, n.kc);
        Put(e, when, 0x30, n.kf << 2);
    };
    pitch(0, key);
    const auto m = Macros(voice, 0, 127, 0, kRate, tickRate);
    for (const auto& p : m.writes) Put(e, p.atSample, p.reg, p.val);
    for (const auto& p : m.pitches) pitch(p.atSample, key + p.offset128 / 128.0);
    Put(e, 0, 8, mask);
    for (const auto& p : m.retriggers) {
        Put(e, p.atSample, 8, 0);
        Put(e, p.atSample, 8, (p.opMask << 3) & mask);
    }
    Put(e, kRate, 8, 0);
    return e;
}

std::vector<int16_t> PlayOpm(const FuiVoice& voice, int key) {
    ymfm::ymfm_interface host;
    ymfm::ym2151 chip(host);
    chip.reset();
    const auto e = OpmEvents(voice, key, 60);
    auto next = e.begin();
    std::vector<int16_t> stereo;
    ymfm::ym2151::output_data sample{};
    uint32_t phase = 0;
    for (uint32_t frame = 0; frame < kRate * 3 / 2; frame++) {
        while (next != e.end() && next->first <= frame) {
            for (auto r : next->second) {
                chip.write(0, r.reg);
                chip.write(1, r.val);
            }
            ++next;
        }
        phase += chip.sample_rate(kClock);
        while (phase >= kRate) {
            chip.generate(&sample, 1);
            phase -= kRate;
        }
        for (int i = 0; i < 2; ++i) stereo.push_back(std::clamp(sample.data[i], -32768, 32767));
    }
    return stereo;
}
} // namespace

Note CreateOpllNote(const FuiVoice& v, int ch, int key, int volume, uint32_t start,
                    uint32_t end, int tickRate) {
    Note n;
    n.startSample = start;
    n.endSample = end;
    Events e;
    const int ctrl = 0x20 + ch;
    auto pitch = [&](uint32_t when, double midi) {
        const auto f = FreqToOpllFnum(std::min(Frequency(midi), 511.0 * 128 * kClock / (72 * 524288)), kClock);
        Put(e, when, 0x10 + ch, f.fnumLow);
        Put(e, when, ctrl, f.fnumHigh | 0x10);
    };
    Put(e, start, 0x30 + ch, (v.opllPreset << 4) | std::min(15, 15 - volume + (v.op[1].tl & 15)));
    pitch(start, key);
    auto m = Macros(v, ch, volume, start, end, tickRate);
    for (const auto& w : m.writes)
        if (w.atSample < end) Put(e, w.atSample, w.reg, w.val);
    for (const auto& p : m.pitches)
        if (p.atSample < end) pitch(p.atSample, key + p.offset128 / 128.0);
    for (const auto& r : m.retriggers)
        if (r.atSample < end) e[r.atSample];
    for (const auto& s : m.susPoints)
        if (s.atSample < end) e[s.atSample];
    uint8_t dh = 0;
    int sus = (v.alg & 1) << 5;
    size_t ri = 0, si = 0;
    for (auto& [at, regs] : e) {
        bool change = false;
        while (si < m.susPoints.size() && m.susPoints[si].atSample <= at) {
            sus = (m.susPoints[si++].sus & 1) << 5;
            change = true;
        }
        for (auto& rv : regs) {
            if (rv.reg == ctrl) {
                rv.val |= sus;
                dh = rv.val;
                change = false;
            }
        }
        dh = (dh & ~0x20) | sus;
        if (change) Put(e, at, ctrl, dh);
        while (ri < m.retriggers.size() && m.retriggers[ri].atSample <= at) {
            Put(e, at, ctrl, dh & ~0x10);
            Put(e, at, ctrl, dh | 0x10);
            ++ri;
        }
        if (!regs.empty()) n.segments.push_back({at, std::move(regs)});
    }
    n.segments.push_back({end, {{static_cast<uint8_t>(ctrl), static_cast<uint8_t>(dh & ~0x10)}}});
    return n;
}

// Expand instrument macros into timestamped chip writes, without producing audio.
std::vector<uint8_t> AuditionTrace(const FuiVoice& v, int key, int tickRate) {
    const bool opm = v.type == kFuiInsOpm;
    Events events;
    if (opm) {
        events = OpmEvents(v, key, tickRate);
    } else {
        uint8_t regs[256]{};
        FuiToOpllUserVoice(v, regs);
        for (int r = 0; r < 8; ++r) Put(events, 0, r, regs[r]);
        auto note = CreateOpllNote(v, 0, key, 15, 1, kRate, tickRate);
        for (auto& s : note.segments)
            for (auto r : s.regs) Put(events, s.atSample, r.reg, r.val);
    }
    std::vector<uint8_t> data;
    auto append = [&](uint32_t word) {
        for (int i = 0; i < 4; ++i) data.push_back(static_cast<uint8_t>(word >> (8*i)));
    };
    append(opm ? 0x314d504fu : 0x314c504fu);
    append(kRate * 3 / 2);
    append(kClock);
    append(opm ? 512 : 1024);
    for (const auto& [when, writes] : events)
        for (auto r : writes) {
            append(when);
            append((r.reg << 8) | r.val);
        }
    return data;
}

std::vector<int16_t> Audition(const FuiVoice& v, int key) {
    if (v.type == kFuiInsOpm) return PlayOpm(v, key);
    Document d;
    d.timeBase.totalSamples = kRate * 3 / 2;
    d.chips.resize(1);
    d.chips[0].vgmChipType = 0x01;
    d.chips[0].clock = kClock;
    d.channels.resize(1);
    if (!v.opllPreset) {
        uint8_t regs[256]{};
        FuiToOpllUserVoice(v, regs);
        GlobalSegment g;
        for (uint8_t r = 0; r < 8; ++r) g.regs.push_back({r, regs[r]});
        d.globals.push_back(g);
    }
    d.channels[0].notes.push_back(CreateOpllNote(v, 0, key, 15, 1, kRate, 60));
    std::string error;
    auto blob = EmitPreviewVgm(d, &error);
    if (blob.empty()) throw std::runtime_error(error);
    auto pcm = speech::RenderVgm(blob, kRate, &error);
    if (pcm.empty()) throw std::runtime_error(error);
    return pcm;
}
