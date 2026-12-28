// Local Studio control bridge. No network, no changes to the source files.
#include "StudioVoice.h"
#include "StudioPlay.h"
#include "Opm2Opll.h"
#include "InstrumentLibrary.h"
#include "PreviewVgm.h"
#include "VgmRender.h"
#include "Utf8Path.h"
#include <filesystem>
#include <iostream>
#include <fstream>
#include <iterator>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace vgmstudio;
namespace fs = std::filesystem;

json Arrange(ConvertResult& result, const json& config);

static std::vector<uint8_t> Bytes(const std::string& path) {
    std::ifstream file(fs::u8path(path), std::ios::binary);
    Require(file.good(), "cannot read " + path);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), {});
}

static void Write(const fs::path& name, const std::vector<uint8_t>& data) {
    std::ofstream file(name, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()), data.size());
    file.close();
    Require(file.good(), "cannot write " + name.u8string());
}

static void SaveJson(const fs::path& path, const json& value) {
    std::ofstream file(path, std::ios::binary);
    file << value;
    file.close();
    Require(file.good(), "cannot write " + path.u8string());
}

static void Project(const std::string& src, const json& config, const fs::path& dest) {
    Require(config.is_object(), "expected config object");
    std::string error;
    Document original;
    if (!Document::LoadJson(src, &original, &error)) throw std::runtime_error(error);
    Require(original.channels.size() == 8 && original.chips.size() == 1 &&
            original.chips[0].vgmChipType == 3, "project requires a single YM2151");
    ConvertOptions options;
    options.collectVoices = true;
    options.deferUserPatches = true;
    options.furPath = config.value("furPath", "");
    options.libraryPath = config.value("libraryPath", "");
    if (config.contains("voices")) {
        for (auto& [slot, row] : config.at("voices").items()) {
            if (row.contains("source")) options.sourceOverrides[slot] = ReadVoice(row.at("source"), kFuiInsOpm);
            if (row.contains("target")) options.targetOverrides[slot] = ReadVoice(row.at("target"), kFuiInsOpll);
            if (row.contains("variantOf")) {
                const auto parent = row.at("variantOf").get<std::string>();
                Require(slot.size() > 6 && slot[2] >= '1' && slot[2] <= '8' &&
                        slot.substr(0,6) == parent.substr(0,6) && row.contains("target") &&
                        row.at("noteIndices").is_array() && !row.at("noteIndices").empty(),
                        "Invalid instrument variant " + slot);
                const int ordinal = std::stoi(slot.substr(6));
                Require(ordinal > 0 && slot == "ch" + slot.substr(2,1) + "ins" + std::to_string(ordinal),
                        "Invalid variant slot");
                const int ch = slot[2]-'1';
                const auto& notes = original.channels.at(ch).notes;
                for (const auto& i : row.at("noteIndices")) {
                    const auto index = IntRange(i, 0, static_cast<int>(notes.size())-1, "note index");
                    Require(options.targetVariants.emplace(std::make_pair(ch, index), std::make_pair(parent, ordinal)).second,
                            "Duplicate instrument variant assignment");
                }
            }
            if (!row.value("holdArp", config.value("holdArp", true)))
                options.legacyArpSlots.insert(slot);
            if (row.value("extendOpenGate", false))
                options.extendOpenGates.insert(slot);
        }
    }
    auto result = ConvertOpmToOpll(original, options);
    Require(result.ok, result.error);
    if (!options.targetVariants.empty()) {
        for (auto& [slot, row] : config.at("voices").items()) {
            if (!row.contains("variantOf")) continue;
            const auto parent = row.at("variantOf").get<std::string>();
            Require(result.voices.count(parent) && !result.voices.count(slot), "Invalid variant source or occupied slot");
            auto& voice = result.voices[slot];
            voice = result.voices.at(parent);
            voice.target = options.targetOverrides.at(slot);
            voice.origin = "override";
        }
    }
    auto view = Arrange(result, config);
    view["voices"] = json::object();
    view["tickRate"] = result.tickRateUsed;
    for (auto& [slot, row] : result.voices) {
        json& item = view["voices"][slot];
        item["origin"] = row.origin;
        item["target"] = VoiceToJson(row.target);
        const auto tags = ParseInstrumentTags(row.target.name);
        if (tags.hasNote) item["fixedMidi"] = tags.noteMidi;
        if (row.source.type == kFuiInsOpm) {
            item["source"] = VoiceToJson(row.source);
            item["sourceKey"] = OpmTimbreKey(row.source);
        }
    }
    if (config.contains("voices"))
        for (const auto& [slot, _] : config.at("voices").items())
            Require(result.voices.count(slot), "unmatched instrument " + slot);
    // Keep historical voice-only conversions byte-identical. Edited timelines
    // must honor sample boundaries even when a release crosses the end.
    const bool edited = (config.contains("notes") && !config.at("notes").empty()) ||
                        (config.contains("added") && !config.at("added").empty()) ||
                        config.value("tempo", 1.0) != 1.0;
    const auto vgm = EmitPreviewVgm(result.doc, &error, config.value("exactTimeline", edited));
    Require(!vgm.empty(), error);
    fs::create_directories(dest);
    if (config.value("writeTargetJson", false) &&
        !result.doc.SaveJson((dest / "target.json").u8string(), false, &error))
        throw std::runtime_error(error);
    Write(dest / "target.vgm", vgm);
    SaveJson(dest / "view.json", view);
}

int main(int argc, char** argv) {
    const auto a = utf8::Args(argc, argv);
    std::string error;
    try {
        if (a.size() == 5 && a[1] == "project") {
            Project(a[2], json::parse(Bytes(a[3])), fs::u8path(a[4]));
        } else if (a.size() == 4 && a[1] == "preview") {
            Document doc;
            if (!Document::LoadJson(a[2], &doc, &error)) throw std::runtime_error(error);
            auto music = EmitPreviewVgm(doc, &error);
            Require(!music.empty(), error);
            Write(fs::u8path(a[3]), music);
        } else if (a.size() == 4 && a[1] == "encode") {
            const auto j = json::parse(Bytes(a[2]));
            const auto v = ReadVoice(j, 0, true);
            auto original = Base64Decode(j.value("originalFuiBase64", ""));
            FuiVoice old;
            const bool unchanged = !original.empty() &&
                DecodeFui(original.data(), original.size(), &old, &error) && VoiceToJson(old) == VoiceToJson(v);
            Write(fs::u8path(a[3]), unchanged ? original : EncodeFui(v, std::move(original)));
        } else if (a.size() == 4 && a[1] == "decode") {
            auto data = Bytes(a[2]);
            FuiVoice v;
            if (!DecodeFui(data.data(), data.size(), &v, &error)) throw std::runtime_error(error);
            auto j = VoiceToJson(v);
            j["originalFuiBase64"] = Base64Encode(data.data(), data.size());
            SaveJson(fs::u8path(a[3]), j);
        } else if (a.size() == 6 && a[1] == "audition-trace") {
            int midi = std::stoi(a[4]), tickRate = std::stoi(a[5]);
            Require(midi >= 0 && midi < 128 && tickRate > 0 && tickRate <= 1000, "invalid note or tick rate");
            Write(fs::u8path(a[3]), AuditionTrace(ReadVoice(json::parse(Bytes(a[2]))), midi, tickRate));
        } else if (a.size() == 4 && a[1] == "stream") {
#ifdef _WIN32
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            speech::RenderVgm(Bytes(a[2]), 44100, &error, std::stoul(a[3]), stdout);
            Require(error.empty() && std::fflush(stdout) == 0, error.empty() ? "PCM write failed" : error);
        } else if ((a.size() == 4 || a.size() == 5) && (a[1] == "render" || a[1] == "audition")) {
            std::vector<int16_t> pcm;
            if (a[1] == "render") {
                unsigned mask = a.size() == 5 ? std::stoul(a[4]) : 0;
                pcm = speech::RenderVgm(Bytes(a[2]), 44100, &error, mask);
            } else {
                int midi = a.size() == 5 ? std::stoi(a[4]) : 69;
                Require(midi >= 0 && midi < 128, "note out of range");
                pcm = Audition(ReadVoice(json::parse(Bytes(a[2]))), midi);
            }
            Require(!pcm.empty(), error);
            Require(speech::WriteWav16Stereo(a[3], pcm, 44100), "cannot write WAV");
        } else {
            throw std::runtime_error("studio project SRC.json CONFIG.json DIR | render IN.vgm OUT.wav [MASK] | stream IN.vgm MASK | "
                "decode IN.fui OUT.json | encode IN.json OUT.fui | audition IN.json OUT.wav [KEY]");
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "invalid or incomplete instrument data\n";
        return 1;
    }
}
