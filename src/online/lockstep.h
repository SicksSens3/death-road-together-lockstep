#pragma once
// Death Road Together, lockstep version: every PC runs the real game; only the players' pads travel.
// This file: patching prog.exe's imports (SDL2, msvcrt) from inside the process, the hook point for the lockstep
// clock, the fake controllers and the frame end (ported from the Rust proxy, src/*.rs in this repo's history).
// Included by online.cpp after log_line.
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
namespace lockstep {

// The slot in prog.exe's import table for dll!name (case-insensitive DLL name), or null.
inline void **import_slot(const char *dll,const char *name){
    auto base=(uint8_t*)GetModuleHandleA(nullptr);
    auto dos=(IMAGE_DOS_HEADER*)base;auto nt=(IMAGE_NT_HEADERS32*)(base+dos->e_lfanew);
    auto &dir=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!dir.VirtualAddress)return nullptr;
    for(auto d=(IMAGE_IMPORT_DESCRIPTOR*)(base+dir.VirtualAddress);d->Name;d++){
        if(_stricmp((const char*)(base+d->Name),dll))continue;
        auto names=(IMAGE_THUNK_DATA32*)(base+(d->OriginalFirstThunk?d->OriginalFirstThunk:d->FirstThunk));
        auto slots=(void**)(base+d->FirstThunk);
        for(int i=0;names[i].u1.AddressOfData;i++){
            if(IMAGE_SNAP_BY_ORDINAL32(names[i].u1.Ordinal))continue;
            auto by=(IMAGE_IMPORT_BY_NAME*)(base+names[i].u1.AddressOfData);
            if(!strcmp((const char*)by->Name,name))return &slots[i];
        }
    }
    return nullptr;
}
// Point dll!name at ours; returns what was there (the real function, or whatever hook came first), or null.
inline void *patch_import(const char *dll,const char *name,void *ours){
    void **slot=import_slot(dll,name);if(!slot)return nullptr;
    DWORD old;if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old))return nullptr;
    void *was=*slot;*slot=ours;VirtualProtect(slot,sizeof(void*),old,&old);
    FlushInstructionCache(GetCurrentProcess(),slot,sizeof(void*));
    return was;
}
// "module+offset" for an address (which DLL an import slot points into).
inline void where(const void *p,char *out,size_t n){
    HMODULE m=nullptr;char path[MAX_PATH]="?";
    if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)p,&m))
        GetModuleFileNameA(m,path,sizeof(path));
    const char *file=strrchr(path,'\\');file=file?file+1:path;
    snprintf(out,n,"%s+%lx",file,(unsigned long)((uintptr_t)p-(uintptr_t)m));
}

// ---------------------------------------------------------------- the clock and the frame (lockstep.rs)
// While lockstep runs, the game sees only virtual time: GetTicks = base + frame * 1000/60 + (main-thread calls
// this frame, at most 16), so its frame limiter passes after 16 polls and every value depends only on the frame
// and the game's own code path; we pace real time to 60 frames a second at the frame end. time() returns the
// session's start time, clock() the virtual milliseconds. Before lockstep starts (the title, the lobby) all of
// it is the real thing.
constexpr uint32_t RngState=0x567f60;    // the game's one LCG word (x 0x41c64e6d), build 26825145 and Moki's runtime
constexpr uintptr_t Things=0x9632e0;     // THING table: id 1-599, 0x304 bytes each
constexpr unsigned ThingSize=0x304,ThingCount=600;

struct Clock {
    bool active=false;
    uint32_t frame=0,calls=0,base_ms=0;
    int32_t start_time=1700000000;
    DWORD main_thread=0;
    LARGE_INTEGER t0{},freq{};
};
inline Clock clock_state;

inline uint32_t (__cdecl *real_get_ticks)();
inline void (__cdecl *real_swap_window)(void*);
inline int32_t (__cdecl *real_time)(int32_t*);
inline int32_t (__cdecl *real_clock)();
inline void (*frame_end_hook)(uint32_t frame);
inline void local_frame(); // set by online.cpp: the lockstep tick (inputs, checks)

inline uint32_t virtual_ms(){return clock_state.base_ms+uint32_t(uint64_t(clock_state.frame)*1000/60);}
inline uint32_t __cdecl hook_get_ticks(){
    auto &c=clock_state;
    if(!c.active)return real_get_ticks();
    if(GetCurrentThreadId()!=c.main_thread)return virtual_ms(); // (audio threads: no count)
    uint32_t extra=c.calls<1000?c.calls:1000;c.calls++; // (a limiter that waits past +16 ms must still get there: the poll count is the game's own, so still deterministic)
    return virtual_ms()+extra;
}
inline int32_t __cdecl hook_time(int32_t *out){
    if(!clock_state.active)return real_time(out);
    if(out)*out=clock_state.start_time;
    return clock_state.start_time;
}
inline int32_t __cdecl hook_clock(){return clock_state.active?int32_t(virtual_ms()):real_clock();}

// A hash of what the simulation holds (the oracle for "still identical"): the RNG word and, for each live thing,
// its id, type, room, position and hitpoints. (Not pointers: they differ between copies.)
inline uint64_t state_hash(uint32_t *rng,unsigned *live){
    uint64_t h=1469598103934665603ull;
    auto mix=[&](uint32_t v){for(int i=0;i<4;i++){h^=(v>>(8*i))&0xff;h*=1099511628211ull;}};
    *rng=*(volatile uint32_t*)RngState;mix(*rng);
    unsigned n=0;
    for(unsigned id=1;id<ThingCount;id++){
        auto t=(const uint8_t*)(Things+id*ThingSize);
        uint16_t tid;memcpy(&tid,t,2);if(!tid)continue;
        n++;uint32_t w;
        mix(id);mix(*(const uint16_t*)(t+2));mix(*(const uint16_t*)(t+4));
        memcpy(&w,t+0x2c,4);mix(w);memcpy(&w,t+0x30,4);mix(w);memcpy(&w,t+0x254,4);mix(w);
    }
    mix(n);*live=n;return h;
}

inline void *game_window;
inline void __cdecl hook_swap_window(void *window){
    game_window=window;
    auto &c=clock_state;
    if(c.active){
        c.frame++;c.calls=0;
        if(frame_end_hook)frame_end_hook(c.frame);
        // pace to 60 a second from the start
        LARGE_INTEGER now;QueryPerformanceCounter(&now);
        int64_t due=c.t0.QuadPart+int64_t(c.frame)*c.freq.QuadPart/60;
        while(now.QuadPart<due){
            int64_t ms=(due-now.QuadPart)*1000/c.freq.QuadPart;
            Sleep(ms>1?DWORD(ms-1):0);QueryPerformanceCounter(&now);
        }
    }
    else local_frame();
    real_swap_window(window);
}

// ---------------------------------------------------------------- fake controllers (pad.rs, localpad.rs)
// The game always sees four controllers, ours, on every PC (a real one exists on one PC only, which would make the
// copies see different devices). Player k of the session is fake controller k, which the game gives to P(k+1)
// (joy_base 0, see seats). Before lockstep, the local real controller drives fake 0 (the title, the lobby); in
// lockstep the input stream drives all four and real input never reaches the game.
constexpr int Fakes=4,FirstInstance=1000;
struct Pad { int16_t axes[6]{}; uint32_t buttons=0; bool operator==(const Pad &o)const{return !memcmp(axes,o.axes,sizeof(axes))&&buttons==o.buttons;} bool operator!=(const Pad &o)const{return !(*this==o);} };
struct Event { uint8_t b[56]; };
inline uint64_t gc_handles[Fakes],joy_handles[Fakes]; // (addresses only: every SDL call that gets one is ours)
inline Pad pads[Fakes];
inline Event queue[256];inline unsigned q_head,q_tail;
inline bool announced;
inline int fake_gc(void *p){for(int k=0;k<Fakes;k++)if(p==&gc_handles[k])return k;return -1;}
inline int fake_joy(void *p){for(int k=0;k<Fakes;k++)if(p==&joy_handles[k])return k;return -1;}
inline void push(const Event &e){if(q_tail-q_head<256)queue[q_tail++%256]=e;}
inline Event event(uint32_t type,uint32_t ticks){Event e{};memcpy(e.b,&type,4);memcpy(e.b+4,&ticks,4);return e;}
// Move pad k to a new state, queueing the button and axis events the change makes.
inline void set_pad(int k,const Pad &now,uint32_t ticks){
    Pad &old=pads[k];int32_t id=FirstInstance+k;
    for(int b=0;b<21;b++){
        bool was=old.buttons>>b&1,is=now.buttons>>b&1;if(was==is)continue;
        Event e=event(is?0x651:0x652,ticks);memcpy(e.b+8,&id,4);e.b[12]=uint8_t(b);e.b[13]=is;push(e);
    }
    for(int a=0;a<6;a++){
        if(old.axes[a]==now.axes[a])continue;
        Event e=event(0x650,ticks);memcpy(e.b+8,&id,4);e.b[12]=uint8_t(a);memcpy(e.b+16,&now.axes[a],2);push(e);
    }
    old=now;
}

// The real SDL (for what the game no longer sees: the local controller) and the functions we stand in for.
inline HMODULE sdl;
template<class F> F sdl_fn(const char *name){if(!sdl)sdl=GetModuleHandleA("SDL2.dll");return (F)(void*)GetProcAddress(sdl,name);}
inline int (__cdecl *real_poll_event)(uint8_t*);
inline int (__cdecl *real_num_joysticks)();
inline int (__cdecl *real_is_game_controller)(int);
inline void *(__cdecl *real_gc_open)(int);
inline void (__cdecl *real_gc_close)(void*);
inline int (__cdecl *real_gc_get_attached)(void*);
inline int16_t (__cdecl *real_gc_get_axis)(void*,int);
inline void *(__cdecl *real_gc_get_joystick)(void*);
inline int32_t (__cdecl *real_joy_instance_id)(void*);
inline const char *(__cdecl *real_joy_name)(void*);
inline int (__cdecl *real_joy_get_attached)(void*);
inline int (__cdecl *real_joy_num_axes)(void*);
inline int (__cdecl *real_joy_num_buttons)(void*);
inline int16_t (__cdecl *real_joy_get_axis)(void*,int);
inline void *(__cdecl *real_joy_open)(int);
inline void (__cdecl *real_joy_close)(void*);

// The local player's own controls (read directly; the game never sees them): the first real controller, and in
// lockstep the keyboard mapped onto a pad (WASD/arrows move, J/Z/Space attack = X, K/E/Enter use = A,
// L/Q/Backspace swap = B, Esc/P Start, Tab Back, 1/2 shoulders).
inline void *local_gc;inline bool local_scan=true;
inline bool keys[512];
inline void scan_local(){
    local_scan=false;
    if(local_gc)return;
    auto num=sdl_fn<int(__cdecl*)()>("SDL_NumJoysticks");
    for(int i=0,n=num();i<n;i++)if(real_is_game_controller(i)){local_gc=real_gc_open(i);if(local_gc)break;}
}
inline Pad local_pad(bool with_keys){
    Pad p;
    if(local_scan)scan_local();
    if(local_gc){
        static auto get_button=sdl_fn<uint8_t(__cdecl*)(void*,int)>("SDL_GameControllerGetButton");
        if(!real_gc_get_attached(local_gc)){local_gc=nullptr;local_scan=true;}
        else{for(int a=0;a<6;a++)p.axes[a]=real_gc_get_axis(local_gc,a);for(int b=0;b<21;b++)if(get_button(local_gc,b))p.buttons|=1u<<b;}
    }
    if(with_keys){
        auto k=[](int s){return keys[s];};
        int x=(k(7)||k(79))-(k(4)||k(80)),y=(k(22)||k(81))-(k(26)||k(82));
        if(x)p.axes[0]=int16_t(x*32767);if(y)p.axes[1]=int16_t(y*32767);
        if(k(13)||k(29)||k(44))p.buttons|=1u<<2;          // X: attack
        if(k(14)||k(8)||k(40)||k(27))p.buttons|=1u<<0;    // A: use / confirm
        if(k(15)||k(20)||k(42)||k(6))p.buttons|=1u<<1;    // B: swap / back
        if(k(41)||k(19))p.buttons|=1u<<6;                 // Start
        if(k(43))p.buttons|=1u<<4;if(k(30))p.buttons|=1u<<9;if(k(31))p.buttons|=1u<<10;
    }
    return p;
}

// Real input the game must not see in lockstep (it differs per PC): keyboard, mouse, controllers, and the window
// events that differ (focus, the mouse entering or leaving, minimising). Keys still reach our own UI first.
inline int (*ui_key)(uint8_t *event); // online.cpp: dr_online_key
inline bool hidden_in_lockstep(const uint8_t *e){
    uint32_t type;memcpy(&type,e,4);
    if(type>=0x300&&type<0x500)return true;
    if(type==0x200){uint8_t what=e[12];return what==2||(what>=7&&what<=13);}
    return false;
}
inline int __cdecl hook_poll_event(uint8_t *ev){
    if(!announced){
        announced=true;
        for(int k=0;k<Fakes;k++){Event e=event(0x653,real_get_ticks());int32_t index=k;memcpy(e.b+8,&index,4);push(e);}
    }
    if(q_head!=q_tail){if(!ev)return 1;memcpy(ev,queue[q_head++%256].b,56);return 1;}
    for(;;){
        int got=real_poll_event(ev);
        if(!got||!ev)return got;
        uint32_t type;memcpy(&type,ev,4);
        if(type>=0x600&&type<0x700){if(type==0x605||type==0x606||type==0x653||type==0x654)local_scan=true;continue;} // real controllers: ours to read
        if(type==0x300||type==0x301){uint32_t scan;memcpy(&scan,ev+16,4);if(scan<512)keys[scan]=type==0x300;}
        if(clock_state.active&&hidden_in_lockstep(ev)){if(ui_key)ui_key(ev);continue;}
        return got;
    }
}
inline int __cdecl hook_num_joysticks(){return Fakes;}
inline int __cdecl hook_is_game_controller(int i){return i>=0&&i<Fakes;}
inline void *__cdecl hook_gc_open(int i){return i>=0&&i<Fakes?&gc_handles[i]:nullptr;}
inline void __cdecl hook_gc_close(void *h){if(fake_gc(h)<0&&real_gc_close)real_gc_close(h);}
inline int __cdecl hook_gc_get_attached(void *h){return fake_gc(h)>=0?1:real_gc_get_attached(h);}
inline int16_t __cdecl hook_gc_get_axis(void *h,int a){int k=fake_gc(h);if(k>=0)return a>=0&&a<6?pads[k].axes[a]:0;return real_gc_get_axis(h,a);}
inline void *__cdecl hook_gc_get_joystick(void *h){int k=fake_gc(h);return k>=0?&joy_handles[k]:real_gc_get_joystick(h);}
inline int32_t __cdecl hook_joy_instance_id(void *j){int k=fake_joy(j);return k>=0?FirstInstance+k:real_joy_instance_id(j);}
inline const char *__cdecl hook_joy_name(void *j){return fake_joy(j)>=0?"Death Road Together player":real_joy_name(j);}
inline int __cdecl hook_joy_get_attached(void *j){return fake_joy(j)>=0?1:real_joy_get_attached(j);}
inline int __cdecl hook_joy_num_axes(void *j){return fake_joy(j)>=0?6:real_joy_num_axes(j);}
inline int __cdecl hook_joy_num_buttons(void *j){return fake_joy(j)>=0?15:real_joy_num_buttons(j);}
inline int16_t __cdecl hook_joy_get_axis(void *j,int a){int k=fake_joy(j);if(k>=0)return a>=0&&a<6?pads[k].axes[a]:0;return real_joy_get_axis(j,a);}
inline void *__cdecl hook_joy_open(int i){return i>=0&&i<Fakes?&joy_handles[i]:nullptr;}
inline void __cdecl hook_joy_close(void *j){if(fake_joy(j)<0&&real_joy_close)real_joy_close(j);}

// Before lockstep, once a frame: the local controller drives fake 0.
inline void local_frame(){if(!clock_state.active){Pad p=local_pad(false);if(p!=pads[0])set_pad(0,p,real_get_ticks());}}

template<class T> bool hook(const char *name,T ours,T &real){real=(T)patch_import("SDL2.dll",name,(void*)ours);
    if(!real)real=sdl_fn<T>(name);return real!=nullptr;}
inline bool install_pads(){
    bool ok=true;
    ok&=hook("SDL_PollEvent",hook_poll_event,real_poll_event);
    ok&=hook("SDL_NumJoysticks",hook_num_joysticks,real_num_joysticks);
    ok&=hook("SDL_IsGameController",hook_is_game_controller,real_is_game_controller);
    ok&=hook("SDL_GameControllerOpen",hook_gc_open,real_gc_open);
    ok&=hook("SDL_GameControllerClose",hook_gc_close,real_gc_close);
    ok&=hook("SDL_GameControllerGetAttached",hook_gc_get_attached,real_gc_get_attached);
    ok&=hook("SDL_GameControllerGetAxis",hook_gc_get_axis,real_gc_get_axis);
    ok&=hook("SDL_GameControllerGetJoystick",hook_gc_get_joystick,real_gc_get_joystick);
    ok&=hook("SDL_JoystickInstanceID",hook_joy_instance_id,real_joy_instance_id);
    ok&=hook("SDL_JoystickName",hook_joy_name,real_joy_name);
    ok&=hook("SDL_JoystickGetAttached",hook_joy_get_attached,real_joy_get_attached);
    ok&=hook("SDL_JoystickNumAxes",hook_joy_num_axes,real_joy_num_axes);
    ok&=hook("SDL_JoystickNumButtons",hook_joy_num_buttons,real_joy_num_buttons);
    ok&=hook("SDL_JoystickGetAxis",hook_joy_get_axis,real_joy_get_axis);
    ok&=hook("SDL_JoystickOpen",hook_joy_open,real_joy_open);
    ok&=hook("SDL_JoystickClose",hook_joy_close,real_joy_close);
    return ok;
}

// A seeded monkey bot (tests): hold a stick direction 20-90 frames, tap A and X, rarely Start. Same seed, same pads.
struct Bot {
    uint64_t rng=1;uint32_t hold=0;int16_t sx=0,sy=0;
    uint64_t next(){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
    Pad step(){
        Pad p;
        if(!hold){static const int d[9][2]={{0,0},{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,-1},{1,-1},{-1,1}};
            auto i=next()%9;sx=int16_t(d[i][0]*32767);sy=int16_t(d[i][1]*32767);hold=20+uint32_t(next()%70);}
        else hold--;
        p.axes[0]=sx;p.axes[1]=sy;
        auto r=next()%100;
        if(r<12)p.buttons|=1;if(r>=12&&r<18)p.buttons|=4;if(r==99&&next()%4==0)p.buttons|=1u<<6;
        return p;
    }
};

// Start the virtual clock now (on the game's thread), at the same point of the game on every copy.
inline void start_clock(uint32_t base_ms,int32_t start_time,uint32_t rng){
    auto &c=clock_state;
    c.base_ms=base_ms;c.start_time=start_time;c.frame=0;c.calls=0;c.main_thread=GetCurrentThreadId();
    QueryPerformanceFrequency(&c.freq);QueryPerformanceCounter(&c.t0);
    *(volatile uint32_t*)RngState=rng;
    c.active=true;
    // every copy gets the same single "focus gained" now (real focus changes differ per PC and are hidden in
    // lockstep, and the game pauses the road when it thinks it lost focus)
    static auto window_id=(uint32_t(__cdecl*)(void*))GetProcAddress(GetModuleHandleA("SDL2.dll"),"SDL_GetWindowID");
    Event e=event(0x200,virtual_ms());uint32_t id=game_window&&window_id?window_id(game_window):1;memcpy(e.b+8,&id,4);e.b[12]=12;push(e);
}

// Once, at dr_online_start (before the game opens controllers): the import hooks. Each passes straight through
// until lockstep starts.
inline bool install_clock(){
    real_get_ticks=(uint32_t(__cdecl*)())patch_import("SDL2.dll","SDL_GetTicks",(void*)hook_get_ticks);
    real_swap_window=(void(__cdecl*)(void*))patch_import("SDL2.dll","SDL_GL_SwapWindow",(void*)hook_swap_window);
    real_time=(int32_t(__cdecl*)(int32_t*))patch_import("msvcrt.dll","time",(void*)hook_time);
    real_clock=(int32_t(__cdecl*)())patch_import("msvcrt.dll","clock",(void*)hook_clock);
    return real_get_ticks&&real_swap_window&&real_time&&real_clock;
}

}
