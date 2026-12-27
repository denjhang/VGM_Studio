// Generic inspection path. libvgm parses commands, runs the real device cores
// and supplies the playback clock. Intercept only public device write callbacks.
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include "player/vgmplayer.hpp"
#include "utils/FileLoader.h"
#include "utils/DataLoader.h"

struct Write { unsigned sample, chip, address, value, command; };
class Trace : public VGMPlayer {
    static inline Trace* active;
    std::unordered_map<void*, unsigned> indices;
    std::vector<CHIP_DEVICE> original;
    std::vector<Write> writes;
    unsigned long long total = 0;
    static constexpr size_t limit = 1000000;
    static UINT8 stopAtLoop(PlayerBase*, void*, UINT8 event, void*) {
        return event == PLREVT_LOOP;
    }
    unsigned note(void* p, unsigned addr, unsigned value) {
        const unsigned id = indices.at(p);
        if (total++ < limit)
            writes.push_back({Tick2Sample(_fileTick), id, addr, value, _filePos});
        return id;
    }
    template<class A, class D, auto fn>
    static void intercept(void* p, A address, D value) {
        const unsigned id = active->note(p, address, value);
        (active->original[id].*fn)(p, address, value);
    }
public:
    void capture(FILE* out) {
        SetEventCallback(stopAtLoop, nullptr);
        const UINT32 samples=Tick2Sample(GetTotalTicks());
        if (!samples || samples > 44100u*60*15) throw std::runtime_error("Expected a VGM with duration 0..15 min");
        if (Start()) throw std::runtime_error("libvgm failed to start");
        active=this;
        std::fprintf(out,"{\"total\":%u,\"loop\":%lld,\"chips\":[",samples,
            GetLoopTicks() ? (long long)samples - Tick2Sample(GetLoopTicks()) : -1);
        original=_devices;
        for(unsigned i=0;i<_devices.size();i++) {
            auto& d=_devices[i];
            std::string name=_devNames.at(i);
            const auto clock=GetChipClock(d.vgmChipType,d.chipID);
            if(d.vgmChipType==0x25) name=(clock&0x80000000)?"ES5506":"ES5505";
            for(char& c:name) if(c=='"'||c=='\\'||(unsigned char)c<32)c=' ';
            std::fprintf(out,"%s{\"name\":\"%s\",\"instance\":%u,\"clock\":%u,\"chip\":%u}",
                 i?",":"",name.c_str(),unsigned(d.chipID),clock&0x3fffffffu,unsigned(d.vgmChipType));
            if(!d.base.defInf.dataPtr) continue;
            indices.emplace(d.base.defInf.dataPtr,i);
            if(d.write8) d.write8=intercept<UINT8,UINT8,&CHIP_DEVICE::write8>;
            if(d.writeM8) d.writeM8=intercept<UINT16,UINT8,&CHIP_DEVICE::writeM8>;
            if(d.writeD16) d.writeD16=intercept<UINT8,UINT16,&CHIP_DEVICE::writeD16>;
            if(d.writeM16) d.writeM16=intercept<UINT16,UINT16,&CHIP_DEVICE::writeM16>;
        }
        std::vector<WAVE_32BS> buf(2048);
        for(unsigned i=0;i<=samples && !(GetState()&PLAYSTATE_END);i+=buf.size())
            Render(buf.size(),buf.data());
        Stop();
        std::fprintf(out,"],\"writes\":%llu,\"truncated\":%s,\"events\":[",total,total>limit?"true":"false");
        bool comma=false;
        for(size_t i=0;i<writes.size();i++) {
            const auto& w=writes[i];
            int port=-1;
            auto reg=w.address, value=w.value;
            // Collapse address/data strobes from one command only for the Yamaha address/data bus.
            const auto chip=original[w.chip].vgmChipType;
            if(((chip>=1 && chip<=3) || (chip>=6 && chip<=0x0d) || chip==0x0f || chip==0x12) &&
               !(reg&1) && i+1<writes.size() && writes[i+1].command==w.command &&
               writes[i+1].chip==w.chip && writes[i+1].address==reg+1) {
                port=reg>>1; reg=value; value=writes[++i].value;
            }
            std::fprintf(out,"%s[%u,%u,%d,%u,%u,%u]",comma?",":"",w.sample,w.chip,port,reg,value,w.command);
            comma=true;
        }
        std::fputs("]}",out);
    }
};
int main(int argc,char** argv) {
    if(argc!=3)return 1;
    auto* loader=FileLoader_Init(argv[1]);
    if(!loader)return 2;
    DataLoader_SetPreloadBytes(loader,0x100);
    if(DataLoader_Load(loader))return 3;
    Trace p;
    p.SetSampleRate(44100);
    if(p.LoadFile(loader)) { std::fputs("Invalid VGM",stderr);return 4; }
    FILE* output=std::fopen(argv[2],"wb");
    if(!output)return 5;
    try { p.capture(output); }
    catch(const std::exception& e){std::fputs(e.what(),stderr);return 6;}
    p.UnloadFile();
    DataLoader_Deinit(loader);
    return std::fclose(output);
}
