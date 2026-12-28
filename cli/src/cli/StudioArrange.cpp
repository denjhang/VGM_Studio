// Apply a reversible edit list to the converted document. Source ids survive sorting/deletion.
#include "StudioVoice.h"
#include "StudioPlay.h"
#include "Opm2Opll.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <sstream>

using namespace vgmstudio;
namespace {
struct Entry {
    Note note;
    json view;
    bool routed = false;
    bool added = false;
    bool moved = false;
    bool hadNext = false;
    bool orphaned = false;
    uint32_t preRoll = 0;
};

std::string Id(int channel, int index) {
    return std::to_string(channel + 1) + ":" + std::to_string(index);
}

int StartOr(const json& patch, const char* name, uint32_t fallback, uint32_t max) {
    if (!patch.contains(name)) return fallback;
    return IntRange(patch.at(name), 0, max, name);
}

uint32_t Scale(uint32_t t, double rate) {
    return static_cast<uint32_t>(std::llround(t / rate));
}

void Fit(Note& n, uint32_t start, uint32_t end) {
    if (start == n.startSample && end == n.endSample) return;
    const double ratio = n.endSample > n.startSample
        ? double(end - start) / double(n.endSample - n.startSample) : 1.0;
    for (auto& seg : n.segments) {
        int64_t delta = static_cast<int64_t>(seg.atSample) - n.startSample;
        seg.atSample = std::clamp<int64_t>(start + std::llround(delta * ratio), start, end);
    }
    n.startSample = start;
    n.endSample = end;
}

// Preserve all patch changes, pitch curves, key edges and sustain bits during edits.
// A key-only write may still affect the upper F-number, so update both bytes as a pair.
void Rewrite(Note& n, int ch, int semitones, int gain) {
    if (!semitones && !gain) return;
    int low = 0;
    const double pitch = std::exp2(semitones / 12.0);
    for (auto& seg : n.segments) {
        std::vector<RegValue> regs;
        for (auto r : seg.regs) {
            if (semitones && r.reg == 0x10 + ch) {
                low = r.val;
                continue;
            }
            if (semitones && r.reg == 0x20 + ch) {
                int block = (r.val >> 1) & 7;
                double f = (low + 256 * (r.val & 1)) * pitch;
                while (f > 511 && block < 7) { f /= 2; ++block; }
                while (f < 256 && block > 0) { f *= 2; --block; }
                int word = std::clamp<int>(std::lround(f), 1, 511);
                regs.push_back({static_cast<uint8_t>(0x10 + ch), static_cast<uint8_t>(word)});
                r.val = (r.val & 0xf0) | (block << 1) | (word >> 8);
            } else if (r.reg == 0x30 + ch && (r.val & 15) != 15) {
                r.val = (r.val & 0xf0) | std::clamp((r.val & 15) - gain, 0, 15);
            }
            regs.push_back(r);
        }
        seg.regs.swap(regs);
    }
}

uint8_t LastControl(const Note& n, int ch) {
    uint8_t control = 0;
    for (const auto& seg : n.segments)
        for (auto r : seg.regs)
            if (r.reg == 0x20 + ch) control = r.val;
    return control;
}

void CloseKey(Note& n, int ch) {
    const auto last = LastControl(n, ch);
    if (last & 0x10)
        n.segments.push_back({n.endSample, {{static_cast<uint8_t>(0x20 + ch),
                                            static_cast<uint8_t>(last & ~0x10)}}});
}

void RenderLane(std::vector<Entry>& entries, Channel& channel, json& view, double tempo,
                json& warnings) {
    int ch = channel.index;
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.note.startSample < b.note.startSample;
    });
    view["notes"] = json::array();
    view["index"] = ch;
    view["name"] = channel.name;
    channel.notes.clear();
    for (size_t i = 0; i < entries.size(); ++i) {
        Entry& e = entries[i];
        Note& n = e.note;
        Entry* next = i + 1 < entries.size() ? &entries[i + 1] : nullptr;
        if (next && (e.routed || next->routed))
            Require(n.endSample <= next->note.startSample, "Track transfer overlaps an existing note on FM" + std::to_string(ch + 1));
        if (next && n.endSample > next->note.startSample &&
            (next->moved || e.moved || next->added || e.added)) {
            std::string message = "FM" + std::to_string(ch + 1) + " @ " +
                                  std::to_string(next->note.startSample);
            Require(!e.added && !next->added, message + " already has a note in this range.");
            Require(n.startSample < next->note.startSample, message + " has two simultaneous attacks.");
            Fit(n, n.startSample, next->note.startSample);
            warnings.push_back(message + " shortened the preceding note to avoid overlap.");
        }
        // A legato continuation has no independent note-off. Close a disconnected
        // key only if the user removed or separated the next block.
        if (e.orphaned || (next && (e.moved || next->moved || next->added) &&
                                      (next->added || next->note.startSample > n.endSample))
                       || (!next && e.moved && e.hadNext))
            CloseKey(n, ch);
        e.view["baseStart"] = n.startSample;
        e.view["baseEnd"] = n.endSample;
        n.startSample = Scale(n.startSample, tempo);
        n.endSample = Scale(n.endSample, tempo);
        for (auto& seg : n.segments) seg.atSample = Scale(seg.atSample, tempo);
        e.view["start"] = n.startSample;
        e.view["end"] = n.endSample;
        // A silent preparation tick can prime the ROM operators in a gap.
        // Keep the score on the grid and never steal a preceding release.
        if (e.preRoll && !n.segments.empty()) {
            const auto prev = channel.notes.empty() ? 0u : channel.notes.back().endSample + 1;
            const auto gap = n.startSample > prev ? n.startSample - prev : 0u;
            const auto lead = std::min(gap, Scale(e.preRoll, tempo));
            n.startSample -= lead;
            for (auto& seg : n.segments) seg.atSample -= lead;
            n.endSample = n.segments.back().atSample;
            e.view["triggerStart"] = n.startSample;
            e.view["triggerEnd"] = n.endSample;
        }
        view["notes"].push_back(std::move(e.view));
        channel.notes.push_back(std::move(n));
    }
}
}  // namespace

json Arrange(ConvertResult& result, const json& config) {
    Document& doc = result.doc;
    TimeBase& base = doc.timeBase;
    const double tempo = config.value("tempo", 1.0);
    Require(tempo >= 0.05 && tempo <= 20.0 && base.totalSamples / tempo < INT32_MAX,
            "tempo must be 0.05..20");
    json view = {{"channels", json::array()}, {"warnings",json::array()}};
    auto& warnings = view["warnings"];
    const auto changes = config.value("notes", json::object());
    auto adds = config.value("added", json::array());
    const auto gains = config.value("channelGain", json::array());
    const auto instrumentGains = config.value("instrumentGain", json::object());
    Require(instrumentGains.is_object(), "expected instrumentGain object");
    std::map<std::string, int> trim;
    for (auto it = instrumentGains.begin(); it != instrumentGains.end(); ++it) {
        Require(result.voices.count(it.key()), "unknown instrument " + it.key());
        trim[it.key()] = IntRange(it.value(), -15, 15, "instrumentGain");
    }
    Require(changes.is_object() && adds.is_array() && gains.is_array() && gains.size() <= 9,
            "expected notes object, added/channelGain arrays");
    Require(adds.size() <= 50000, "too many new notes");
    // An additional source slot can trigger the same FM9 patch as a FUI
    // link. Derive attacks after edits so moving a hit also moves its layer.
    const auto layers = config.value("fm9Layers", json::object());
    Require(layers.is_object(), "expected fm9Layers object");
    for (auto it = layers.begin(); it != layers.end(); ++it) {
        Require(result.voices.count("ch9ins1") && result.voices.count(it.key()) &&
                it.key() != "ch9ins1", "invalid FM9 layer source");
        IntRange(it.value().at("midi"), 0, 127, "layer midi");
        IntRange(it.value().at("volume"), 0, 15, "layer volume");
        IntRange(it.value().at("ticks"), 1, 255, "layer ticks");
    }
    std::map<std::string, std::string> layerParents;
    std::vector<std::pair<int, Entry>> transfers;
    std::array<std::vector<Entry>, 9> lanes;
    std::array<int, 9> gain{};
    for (size_t i = 0; i < gains.size(); ++i)
        gain[i] = IntRange(gains[i], -15, 15, "channelGain");
    size_t consumed = 0;
    size_t reportId = 0;
    std::map<std::string, json> metadata;
    for (auto& channel : doc.channels) {
        const int ch = channel.index;
        auto& items = lanes.at(ch);
        for (size_t index = 0; index < channel.notes.size(); ++index) {
            const auto id = Id(ch, index);
            const bool isLink = ch == 8;
            json note;
            json edit = json::object();
            if (isLink) {
                const auto& source = result.linkReports.at(index);
                const auto parent = Id(source.sourceChannel, source.sourceIndex);
                note = metadata.at(parent);
                note["slot"] = "ch9ins1";
                note["link"] = parent;
                note["volume"] = source.volume;
                note["program"] = result.voices.at("ch9ins1").target.opllPreset;
                if (changes.contains(parent)) edit = changes.at(parent);
            } else {
                const auto& r = result.reports.at(reportId++);
                const auto slot = "ch" + std::to_string(ch + 1) + "ins" + std::to_string(r.ordinal);
                note = {{"slot",slot}, {"kc",r.kc}, {"kf",r.kf}, {"tl",r.srcCarrierTl},
                        {"program",r.program}, {"volume",r.volume}};
                metadata.emplace(id, note);
            }
            if (changes.contains(id)) {
                ++consumed;
                edit.update(changes.at(id));
            }
            if (edit.value("deleted", false)) {
                if (!items.empty()) items.back().orphaned = true;
                continue;
            }
            Entry e;
            e.note = std::move(channel.notes[index]);
            auto& n = e.note;
            e.hadNext = index + 1 < channel.notes.size();
            const int trans = edit.contains("transpose") ?
                IntRange(edit.at("transpose"), -96, 96, "transpose") : 0;
            const int from = note.at("volume");
            const int vol = edit.contains("volume") ? IntRange(edit.at("volume"),0,15,"volume") : from;
            note["volume"] = vol;
            note["index"] = index;
            note["transpose"] = trans;
            e.view = std::move(note);
            if (edit.contains("start") || edit.contains("end")) {
                uint32_t start = StartOr(edit, "start", n.startSample, base.totalSamples);
                uint32_t end = StartOr(edit, "end",
                    std::min(base.totalSamples, start + n.endSample - n.startSample), base.totalSamples);
                Require(start < end, id + " must end after its start.");
                e.moved = n.startSample != start || n.endSample != end;
                Fit(n, start, end);
            }
            // Sum all offsets before limiting the four-bit attenuation.
            const auto slot = e.view.at("slot").get<std::string>();
            if (config.contains("voices") && config.at("voices").contains(slot) &&
                config.at("voices").at(slot).value("primeSilentTick", false)) {
                const auto& v = result.voices.at(slot).target;
                const auto& volMacro = v.macros[0];
                if (v.opllPreset > 0 && !volMacro.val.empty() && volMacro.val.front() == 0 &&
                    !volMacro.delay && !volMacro.type && ParseInstrumentTags(v.name).noteOffSelf &&
                    result.tickRateUsed > 0 && n.startSample < base.totalSamples)
                    e.preRoll = std::lround(double(base.sampleRate) / result.tickRateUsed);
            }
            const int dest = !isLink && edit.contains("channel") ?
                IntRange(edit.at("channel"),1,9,"channel") - 1 : ch;
            Rewrite(n, ch, trans, gain[dest] + trim[slot] + vol - from);
            if (!isLink && layers.contains(slot) && n.startSample < n.endSample) {
                const auto& layer = layers.at(slot);
                const auto layerId = "layer-" + std::to_string(ch + 1) + "-" + std::to_string(index);
                const auto duration = std::max(1LL, std::llround(layer.at("ticks").get<int>()
                                      * double(base.sampleRate) / result.tickRateUsed));
                const auto end = std::min<int64_t>(n.endSample, n.startSample + duration);
                const auto level = std::clamp(layer.at("volume").get<int>() + vol - from, 0, 15);
                adds.push_back({{"id",layerId}, {"channel",9}, {"slot","ch9ins1"},
                                {"start",n.startSample}, {"end",end},
                                {"midi",layer.at("midi")}, {"volume",level}});
                layerParents.emplace(layerId, id);
            }
            if (dest == ch) {
                items.push_back(std::move(e));
            } else {
                // Carry the entire register trace, including fine pitch and
                // legato continuations. Keep source IDs stable for later edits.
                for (auto& segment : n.segments) for (auto& r : segment.regs)
                    if (r.reg == 0x10+ch || r.reg == 0x20+ch || r.reg == 0x30+ch)
                        r.reg = static_cast<uint8_t>(r.reg-ch+dest);
                e.routed = true;
                e.view["sourceChannel"] = ch + 1;
                e.view["sourceIndex"] = index;
                e.view["index"] = "from-" + std::to_string(ch+1) + "-" + std::to_string(index);
                transfers.emplace_back(dest, std::move(e));
            }
        }
    }
    Require(consumed == changes.size(), "unknown note id");
    for (auto& [dest, e] : transfers) lanes[dest].push_back(std::move(e));
    std::set<std::string> ids;
    for (const auto& add : adds) {
        const auto id = add.at("id").get<std::string>();
        Require(!id.empty() && ids.insert(id).second, "invalid or duplicate added note id");
        const int ch = IntRange(add.at("channel"), 1, 9, "channel") - 1;
        const auto slot = add.at("slot").get<std::string>();
        Require(result.voices.count(slot), "unknown instrument " + slot);
        const auto& v = result.voices.at(slot).target;
        const int key = IntRange(add.at("midi"),0,127,"midi");
        const int vol = add.contains("volume") ? IntRange(add.at("volume"),0,15,"volume") : 15;
        const auto start = IntRange(add.at("start"),0,base.totalSamples,"start");
        const auto end = IntRange(add.at("end"),start+1,base.totalSamples,"end");
        Entry e;
        e.added = true;
        e.note = CreateOpllNote(v, ch, key, vol, start, end, result.tickRateUsed);
        e.note.id = static_cast<int>(doc.channels[ch].notes.size() + ids.size());
        Rewrite(e.note, ch, 0, gain[ch] + trim[slot]);
        e.view = {{"index",id}, {"slot",slot}, {"midi",key}, {"volume",vol}, {"program",v.opllPreset},
                  {"kc",0}, {"kf",0}, {"tl",0}, {"transpose",0}, {"added",true}};
        if (layerParents.count(id)) e.view["link"] = layerParents.at(id);
        lanes[ch].push_back(std::move(e));
    }
    for (auto& c : doc.channels)
        RenderLane(lanes[c.index], c, view["channels"][c.index], tempo, warnings);
    for (auto& g : doc.globals) g.atSample = Scale(g.atSample, tempo);
    base.totalSamples = Scale(base.totalSamples, tempo);
    if (base.loopSample >= 0) base.loopSample = Scale(base.loopSample, tempo);
    OpllPatchPlan patches;
    CustomPatchPriority priority;
    for (const auto& c : doc.channels) {
        for (const auto& n : view["channels"][c.index]["notes"]) {
            const auto slot = n.at("slot").get<std::string>();
            const auto& voice = result.voices.at(slot).target;
            if (config.contains("voices") && config.at("voices").contains(slot) &&
                config.at("voices").at(slot).value("holdSharedPatch", false))
                priority.holdSharedPatch.at(c.index).insert(patches.at(c.index).size());
            patches.at(c.index).push_back(UserPatch(voice));
        }
    }
    std::string error;
    if (config.contains("customPriority")) {
        const auto& order = config.at("customPriority");
        Require(order.is_array() && order.size() == 9, "Expected nine priority channels.");
        std::set<int> used;
        for (int i = 0; i < 9; ++i) {
            const int ch = IntRange(order[i], 1, 9, "priority channel") - 1;
            Require(used.insert(ch).second, "Duplicate priority channel.");
            priority.channels[i] = ch;
        }
        view["customPriority"] = order;
    }
    if (!ScheduleUserPatches(doc, patches, error, config.contains("customPriority") ? &priority : nullptr))
        throw std::runtime_error(error);
    if (!priority.warning.empty()) warnings.push_back(priority.warning);
    view["timeBase"] = {{"sampleRate", base.sampleRate}, {"loopSample", base.loopSample},
                        {"totalSamples",base.totalSamples}, {"vgmRate", base.vgmRate}};
    return view;
}
