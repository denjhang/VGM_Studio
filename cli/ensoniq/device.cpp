// SPDX-License-Identifier: GPL-2.0-or-later
// libvgm adapter for Furnace's cam900 vgsound_emu fork (zlib license).
#include <cstring>
#include "es5505.hpp"
#include "es5506.hpp"
#include "emu/EmuHelper.h"
#include "emu/SoundDevs.h"

namespace {
template<class T> struct Chip : T {
    using T::T;
    unsigned voices() const { return this->m_active+1; }
};

struct Device : es550x_intf {
    DEV_DATA data{this};
    const UINT32 clock;
    const bool otto;
    const unsigned outputs;
    std::unique_ptr<Chip<es5505_core>> five;
    std::unique_ptr<Chip<es5506_core>> six;
    std::array<std::vector<UINT8>,4> banks;
    DEVCB_SRATE_CHG rateChanged=nullptr;
    void* rateParam=nullptr;
    UINT32 rate=0,mask=0;

    explicit Device(const DEV_GEN_CFG& cfg)
        : clock(cfg.clock),otto(cfg.flags&0x80),
          outputs(std::min<unsigned>((cfg.flags&15)?(cfg.flags&15):6,otto?6:4)) {
        if(otto) six.reset(new Chip<es5506_core>(*this));
        else five.reset(new Chip<es5505_core>(*this));
        reset();
    }
    void updateRate(){
        const unsigned voices=otto?six->voices():five->voices();
        const UINT32 next=std::max<UINT32>(1,clock/(16*voices));
        if(rate==next)return;
        rate=next;
        if(rateChanged)rateChanged(rateParam,rate);
    }
    void mute(UINT32 bits){
        mask=bits;
        for(int i=0;i<32;i++){
            if(otto)six->set_mute(i,(bits>>i)&1);
            else five->set_mute(i,(bits>>i)&1);
        }
    }
    void reset(){
        if(otto){
            six->reset();
            // Furnace's default 16-bit word clock. VGM writes can override it.
            six->regs_w(32,10,1); six->regs_w(32,11,17); six->regs_w(32,12,32);
            six->regs_w(0,12,8);
        }else five->reset();
        mute(mask);
        updateRate();
    }
    void upload(UINT32 offset,UINT32 len,const UINT8* src){
        // Furnace vgmOps encodes the bank in the top nibble of block 0x90.
        const UINT32 size=otto?0x400000:0x200000;
        const UINT32 bank=offset>>28;
        offset&=0x0fffffff;
        if(bank>=(otto?4u:2u)||offset>=size||!len||!src)return;
        auto& bytes=banks[bank];
        len=std::min(len,size-offset);
        if(bytes.size()<offset+len)bytes.resize(offset+len);
        std::memcpy(bytes.data()+offset,src,len);
    }
    s16 read_sample(u8 bank,u32 address) override {
        const auto& bytes=banks[bank&3];
        const size_t p=size_t(address)*2;
        if(p+1>=bytes.size())return 0;
        return s16(bytes[p]|(UINT16(bytes[p+1])<<8));
    }
    void frame(DEV_SMPL& left,DEV_SMPL& right){
        left=right=0;
        if(otto){
            six->tick_perf();
            for(unsigned c=0;c<outputs;c++){
                left+=six->lout(c); right+=six->rout(c);
            }
        }else{
            // OTIS advances one voice per tick. OTTO advances a whole frame.
            for(unsigned i=0;i<five->voices();i++)five->tick_perf();
            for(unsigned c=0;c<outputs;c++){
                left+=five->lout(c); right+=five->rout(c);
            }
        }
    }
};

Device& dev(void* p){return *static_cast<Device*>(static_cast<DEV_DATA*>(p)->chipInf);}
void reset(void* p){dev(p).reset();}
void stop(void* p){delete &dev(p);}
void update(void* p,UINT32 n,DEV_SMPL** out){
    for(UINT32 i=0;i<n;i++)dev(p).frame(out[0][i],out[1][i]);
}
void mute(void* p,UINT32 mask){dev(p).mute(mask);}
void callback(void* p,DEVCB_SRATE_CHG f,void* arg){dev(p).rateChanged=f;dev(p).rateParam=arg;}
void upload(void* p,UINT32 off,UINT32 n,const UINT8* src){dev(p).upload(off,n,src);}
void write8(void* p,UINT8 addr,UINT8 value){
    auto& d=dev(p);
    if(d.otto)d.six->write(addr,value);
    else {
        const UINT8 reg=addr>>1;
        const UINT16 old=d.five->read(reg);
        d.five->write(reg,(addr&1)?(old&0xff00)|value:(old&0xff)|(UINT16(value)<<8));
    }
    d.updateRate();
}
void write16(void* p,UINT8 addr,UINT16 value){
    auto& d=dev(p);
    if(d.otto){
        d.six->write(addr*2,value>>8);
        d.six->write(addr*2+1,value&255);
    }else d.five->write(addr,value);
    d.updateRate();
}
UINT8 start(const DEV_GEN_CFG* cfg,DEV_INFO* info);
const DEVDEF_RWFUNC funcs[]={
    {RWF_REGISTER|RWF_WRITE,DEVRW_A8D8,0,reinterpret_cast<void*>(write8)},
    {RWF_REGISTER|RWF_WRITE,DEVRW_A8D16,0,reinterpret_cast<void*>(write16)},
    {RWF_MEMORY|RWF_WRITE,DEVRW_BLOCK,0,reinterpret_cast<void*>(upload)},
    {RWF_CHN_MUTE|RWF_WRITE,DEVRW_ALL,0,reinterpret_cast<void*>(mute)},
    {}
};
const DEV_DEF core={"ES5505/ES5506","vgsound_emu",0x56475345,
    start,stop,reset,update,nullptr,mute,nullptr,callback,nullptr,nullptr,funcs};
UINT8 start(const DEV_GEN_CFG* cfg,DEV_INFO* info){
    if(!cfg||!cfg->clock)return 1;
    auto* d=new Device(*cfg);
    INIT_DEVINF(info,&d->data,d->rate,&core);
    return 0;
}
const char* name(const DEV_GEN_CFG* cfg){
    return !cfg?"ES5505/ES5506":(cfg->flags&0x80)?"ES5506":"ES5505";
}
UINT16 channels(const DEV_GEN_CFG*){return 32;}
const char** labels(const DEV_GEN_CFG*){return nullptr;}
const DEVLINK_IDS* links(const DEV_GEN_CFG*){return nullptr;}
}
extern "C" const DEV_DECL sndDev_ES5506={DEVID_ES5506,name,channels,labels,links,{&core,nullptr}};
