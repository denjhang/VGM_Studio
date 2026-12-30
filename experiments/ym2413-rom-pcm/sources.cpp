// Isolated dry TinySoundFont renderer. The driver uses a private scratch directory.
#define TSF_IMPLEMENTATION
#include "tsf.h"
#include <algorithm>
#include <cstdio>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    tsf *synth = tsf_load_filename(argv[1]);
    if (!synth) return 2;
    constexpr int rate = 44100, block = TSF_RENDER_EFFECTSAMPLEBLOCK;
    tsf_set_output(synth, TSF_MONO, rate, 0);
    int bank, program, key, vel, gate;
    int serial = 0;
    while (std::scanf("%d%d%d%d%d", &bank, &program, &key, &vel, &gate) == 5) {
        int preset = tsf_get_presetindex(synth, bank, program);
        if (preset < 0 || tsf_active_voice_count(synth)) return 3;
        // TSF 0.9 truncates (velocity * 127) when selecting regions.
        float v = vel / 127.f;
        if (int(v * 127) != vel) v += 0.000001f;
        if (!tsf_note_on(synth, preset, key, v) || !tsf_active_voice_count(synth)) return 4;
        std::vector<int> slots;
        for (int i = 0; i < synth->voiceNum; ++i) {
            const auto &voice = synth->voices[i];
            if (voice.playingPreset < 0) continue;
            if (voice.ampenv.midiVelocity != vel) return 5;
            slots.push_back(i);
            const auto &r = *voice.region;
            const auto &e = voice.ampenv.parameters;
            std::printf("zone %u %u %u %u %u %u %u %u %d %d %d %d %d "
                        "%.8g %.8g %.8g %.8g %.8g %.8g %.8g\n",
                        r.lokey, r.hikey, r.lovel, r.hivel, r.offset, r.sample_rate,
                        voice.loopStart, voice.loopEnd, r.loop_mode, r.pitch_keycenter,
                        r.pitch_keytrack, r.transpose, r.tune, voice.noteGainDB,
                        e.delay, e.attack, e.hold, e.decay, e.sustain, e.release);
        }
        // Long one-shot cymbals can ring for more than five seconds.
        std::vector<float> audio(gate + 20 * rate);
        int pos = 0;
        std::vector<int> wraps(synth->voiceNum);
        std::vector<double> prev(synth->voiceNum);
        auto render = [&](int count) {
            tsf_render_float(synth, audio.data() + pos, count, 0);
            pos += count;
            for (int i : slots) {
                const auto &voice = synth->voices[i];
                if (voice.playingPreset >= 0 && voice.sourceSamplePosition < prev[i]) ++wraps[i];
                prev[i] = voice.sourceSamplePosition;
            }
        };
        while (pos < gate) render(std::min(block, gate - pos));
        std::printf("held");
        for (int i : slots) std::printf(" %d", wraps[i]);
        tsf_note_off(synth, preset, key);
        while (tsf_active_voice_count(synth)) {
            if (pos + block > int(audio.size())) return 6;
            render(block);
        }
        std::printf("\ntotal");
        for (int i : slots) std::printf(" %d", wraps[i]);
        std::printf("\n");
        char name[64];
        std::snprintf(name, sizeof name, "%d.f32", serial++);
        FILE *out = std::fopen(name, "wb");
        if (!out || std::fwrite(audio.data(), sizeof(float), pos, out) != size_t(pos)) return 7;
        std::fclose(out);
    }
    tsf_close(synth);
}
