// Exercise each physical register bus through libvgm. The input is a single
// periodic test waveform in a nonzero sample bank, with no external ROMs.
#include "emu/SoundEmu.h"
#include "emu/SoundDevs.h"
#include <array>
#include <cstdio>
#include <stdexcept>

static void require(bool ok,const char* reason){
    if(!ok)throw std::runtime_error(reason);
}
template<class Fn> static Fn method(DEV_INFO& chip,UINT8 kind,UINT8 type){
    void* f=nullptr;
    SndEmu_GetDeviceFunc(chip.devDef,kind|RWF_WRITE,type,0,&f);
    require(f,"missing device method");
    return reinterpret_cast<Fn>(f);
}
static void check(bool otto){
    DEV_GEN_CFG cfg{};
    cfg.clock=16000000;cfg.flags=(otto?0x80:0)|2;
    DEV_INFO d{};
    require(!SndEmu_Start(DEVID_ES5506,&cfg,&d),"start");
    auto* state=d.dataPtr;
    auto upload=method<DEVFUNC_WRITE_BLOCK>(d,RWF_MEMORY,DEVRW_BLOCK);
    auto byte=method<DEVFUNC_WRITE_A8D8>(d,RWF_REGISTER,DEVRW_A8D8);
    auto word=method<DEVFUNC_WRITE_A8D16>(d,RWF_REGISTER,DEVRW_A8D16);
    auto write=[&](unsigned reg,unsigned value){
        if(otto)for(int i=0;i<4;i++)byte(state,reg*4+i,value>>(24-8*i));
        else word(state,reg,value);
    };
    std::array<UINT8,512> rom{};
    for(unsigned i=0;i<256;i++)rom[2*i+1]=((i&31)-16)*2;
    upload(state,0xffffffffu,rom.size(),rom.data());
    upload(state,0x10000000,256,rom.data());
    upload(state,0x10000100,256,rom.data()+256);
    UINT32 rate=0;
    d.devDef->SetSRateChgCB(state,[](void* p,UINT32 v){*static_cast<UINT32*>(p)=v;},&rate);
    write(15,0);
    write(otto?11:13,15);
    require(rate==62500,"ACT rate");
    if(otto){
        write(15,32);write(1,0);write(2,255<<11);write(3,0);
        write(15,0);write(1,1<<11);write(2,0xf800);write(4,0);
        write(7,0xffff);write(9,0xffff);write(0,0x4708);
    }else{
        write(1,1<<10);write(4,1);write(5,0xfe00);write(6,0xfff0);write(7,0xfff0);
        write(8,0xf800);write(9,0);write(0,0x0d0c);
    }
    DEV_SMPL l[512],r[512];DEV_SMPL* outputs[]={l,r};
    auto run=[&](){
        d.devDef->Update(state,512,outputs);
        int peak=0;
        for(int i=2;i<512;i++){
            // A zero ES5506 volume can round negative samples down by one.
            require(r[i]>=-1&&r[i]<=1,"stereo isolation");
            if(l[i]>peak)peak=l[i];
        }
        return peak;
    };
    const int peak=run();
    std::printf("%s peak %d\n",otto?"ES5506":"ES5505",peak);
    require(peak>0,"silent bank");
    d.devDef->SetMuteMask(state,1);require(!run(),"mute");
    d.devDef->SetMuteMask(state,0);require(run()>0,"loop");
    d.devDef->Reset(state);require(!run(),"reset");
    SndEmu_Stop(&d);
}
int main(){
    try{check(false);check(true);}
    catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
