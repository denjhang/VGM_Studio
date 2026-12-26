// JSON used only by the Studio control surface. Keep source song JSON unchanged.
#pragma once

#include <nlohmann/json.hpp>
#include <stdexcept>
#include "FuiVoice.h"
#include "FurFile.h"

namespace vgmstudio {
using json = nlohmann::json;

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Macro, val, type, mode, loop, rel, delay,
                                                 speed, linger, activeRelease)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FuiOperator, enable, am, ar, dr, mult, rr, sl,
    tl, dt2, rs, dt, d2r, ssgEnv, dam, dvb, egt, ksl, sus, vib, ws, ksr, kvs)

inline json VoiceToJson(const FuiVoice& v) {
    return {{"type",v.type}, {"name",v.name}, {"alg",v.alg}, {"fb",v.fb}, {"fms",v.fms},
            {"ams",v.ams}, {"ops",v.ops}, {"opllPreset",v.opllPreset}, {"block",v.block},
            {"fmsLFO",v.fmsLFO}, {"amsLFO",v.amsLFO}, {"tremLFO",v.tremLFO},
            {"op",v.op}, {"macros",v.macros}, {"opMacros",v.opMacros}};
}

inline void Require(bool valid, const std::string& msg) {
    if (!valid) throw std::runtime_error(msg);
}

inline int IntRange(const json& j, int lo, int hi, const char* label) {
    Require(j.is_number_integer() && j >= lo && j <= hi, std::string("invalid ") + label);
    return j.get<int>();
}

inline Macro ReadMacro(const json& j) {
    const auto m = j.get<Macro>();
    Require(m.type >= 0 && m.type <= 2 && m.val.size() <= 255 && m.mode >= 0 && m.mode <= 7 &&
            m.loop >= 0 && m.loop <= 255 && m.rel >= 0 && m.rel <= 255 && m.delay >= 0 &&
            m.delay <= 255 && m.speed >= 0 && m.speed <= 255, "invalid macro");
    if (m.type != 0)
        for (int x : m.val)
            Require(x >= -65535 && x <= 65535, "invalid ADSR/LFO parameter");
    return m;
}

inline FuiVoice ReadVoice(const json& j, int type = 0, bool file = false) {
    FuiVoice v;
    v.type = j.at("type").get<int>();
    Require(file || ((v.type == kFuiInsOpm || v.type == kFuiInsOpll) && (!type || type == v.type)),
            "expected an OPM or OPLL voice matching the selected slot");
    v.name = j.value("name", "");
    auto tags = ParseInstrumentTags(v.name);
    Require(v.name.size() < 1024 && tags.noteOffTicks >= 0 && tags.noteOffTicks <= 3600,
            "invalid voice name or noteoff");
    v.ops = j.value("ops", v.type == kFuiInsOpm ? 4 : 2);
    v.alg = j.value("alg", 0);
    v.fb = j.value("fb", 0);
    v.fms = j.value("fms", 0);
    v.ams = j.value("ams", 0);
    v.opllPreset = j.value("opllPreset", 0);
    v.block = j.value("block", 0);
    v.fmsLFO = j.value("fmsLFO", false);
    v.amsLFO = j.value("amsLFO", false);
    v.tremLFO = j.value("tremLFO", false);
    Require(v.ops == 2 || v.ops == 4, "invalid operator count");
    Require(v.opllPreset >= 0 && v.opllPreset <= (file ? 31 : 15), "OPLL requires preset 0..15");
    const auto& ops = j.at("op");
    Require(ops.is_array() && ops.size() <= 4 && ops.size() >= (v.type == kFuiInsOpm ? 4u : 2u),
            "invalid FM operators");
    for (size_t i = 0; i < ops.size(); ++i) v.op[i] = ops[i].get<FuiOperator>();
    if (j.contains("macros")) {
        const auto& a = j.at("macros");
        Require(a.is_array() && a.size() <= kMacroCount, "invalid macro count");
        for (size_t i = 0; i < a.size(); ++i) v.macros[i] = ReadMacro(a[i]);
    }
    if (j.contains("opMacros")) {
        const auto& a = j.at("opMacros");
        Require(a.is_array() && a.size() <= 4, "invalid operator macro count");
        for (size_t i = 0; i < a.size(); ++i) {
            Require(a[i].is_array() && a[i].size() <= kOpMacroCount, "invalid operator macros");
            for (size_t k = 0; k < a[i].size(); ++k) v.opMacros[i][k] = ReadMacro(a[i][k]);
        }
    }
    return v;
}
}  // namespace vgmstudio
