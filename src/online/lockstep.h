#pragma once
// Death Road Together, lockstep version: every PC runs the real game; only the players' pads travel.
// This file: patching prog.exe's imports (SDL2, msvcrt) from inside the process, the hook point for the lockstep
// clock, the fake controllers and the frame end (ported from the Rust proxy, src/*.rs in this repo's history).
// Included by online.cpp after log_line.
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <initializer_list>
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

// The game's main loop (_mad_run 0x404eb0) turns GetTicks into logic ticks (ms * logic_rate / 1000, rate 60) and runs
// one update (_state_update) per elapsed tick, then renders once. So in lockstep the time it sees depends on the frame
// only: base + ceil(frame * 1000 / 60). No poll counting: drawing code polls a different number of times on each
// copy (text animations...), and any poll that moved time would change how many updates a frame runs.
inline uint32_t virtual_ms(){return clock_state.base_ms+uint32_t((uint64_t(clock_state.frame)*1000+59)/60);}
// While the script VM is (re)built for a lockstep load, the clock reads one fixed time on every copy (see
// script_init_pinned).
constexpr uint32_t HoldMs=100000000;
inline volatile bool init_hold;
inline uint32_t __cdecl hook_get_ticks(){
    if(init_hold)return HoldMs;
    if(!clock_state.active)return real_get_ticks();
    return virtual_ms();
}
inline int32_t __cdecl hook_time(int32_t *out){
    if(init_hold){if(out)*out=1700000000;return 1700000000;}
    if(!clock_state.active)return real_time(out);
    if(out)*out=clock_state.start_time;
    return clock_state.start_time;
}
inline int32_t __cdecl hook_clock(){return init_hold?int32_t(HoldMs):clock_state.active?int32_t(virtual_ms()):real_clock();}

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

// The x87 control word (precision and rounding of every float sum the game does): graphics drivers and overlays
// (OBS, Discord, Steam) may change it on one PC and not another, which makes the same maths give different answers.
// In lockstep it is pinned to one value on every copy: at the sync, after each draw and after each frame's swap.
// fpu_seen: the first other value found (for the split report), fpu_fixes: how often it had to be put back.
constexpr uint16_t PinnedFpu=0x027F; // 53-bit precision, round to nearest, all exceptions masked
inline uint16_t fpu_seen;inline uint32_t fpu_fixes;
inline void pin_fpu(){
    uint16_t cw;__asm__ volatile("fnstcw %0":"=m"(cw));
    if(cw==PinnedFpu)return;
    if(!fpu_seen)fpu_seen=cw;fpu_fixes++;
    uint16_t w=PinnedFpu;__asm__ volatile("fldcw %0"::"m"(w));
}
inline void *game_window;
inline bool display_locked;inline void display_unlock_if_done(); // (the display lock, below)
// Set from the sync until the next frame end: the rest of the game's current update batch is skipped (its length
// came from this copy's real clock, before the sync). See install_batch_skip.
inline volatile uint8_t skip_batch;
inline bool skip_next_swap;
constexpr uint32_t ParticleSeed=0x3C6EF372;inline uint32_t particle_rng=ParticleSeed; // (the particles' own RNG: install_particle_rng)
inline void __cdecl hook_swap_window(void *window){
    game_window=window;
    auto &c=clock_state;
    if(c.active){
        c.frame++;c.calls=0;skip_batch=0;
        if(frame_end_hook)frame_end_hook(c.frame);
        if(display_locked)display_unlock_if_done();
        // pace to 60 a second from the start
        LARGE_INTEGER now;QueryPerformanceCounter(&now);
        int64_t due=c.t0.QuadPart+int64_t(c.frame)*c.freq.QuadPart/60;
        // far behind our own schedule (this PC froze: a long load, a stall): pace on from now instead of rushing the
        // missed frames through, which only runs into the others' inputs and stutters until it has caught up
        if(now.QuadPart-due>c.freq.QuadPart/10){c.t0.QuadPart+=now.QuadPart-due;due=now.QuadPart;}
        while(now.QuadPart<due){
            int64_t ms=(due-now.QuadPart)*1000/c.freq.QuadPart;
            Sleep(ms>1?DWORD(ms-1):0);QueryPerformanceCounter(&now);
        }
    }
    else local_frame();
    if(skip_next_swap)skip_next_swap=false; // (this frame is on screen already: shown while we waited, ls_menu.h)
    else real_swap_window(window);
    if(c.active)pin_fpu();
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

// The display lock. The game's world view comes from its window: the window size sets the zoom and the view
// (0x472330: 1280x720 -> 640x360 at 2x, 1920x1080 -> 480x270 at 4x), and the game updates and spawns from the tiles
// in view, clamps the camera and lays out its menus with it. Two PCs with different monitors were running different
// games (zombies spawned on different tiles). In lockstep every copy's game is told its window is LockW x LockH, so
// every copy simulates the same view; what it draws is fitted into the real window (glViewport/glScissor scaled,
// black bars when the shape differs). Drawing still happens at the real resolution, so the pixels stay sharp.
constexpr int LockW=1280,LockH=720;
inline int lock_real_w,lock_real_h; // the real window size the game would have now (its window events, swallowed)
inline void (__stdcall *real_gl_viewport)(int,int,int,int);
inline void (__stdcall *real_gl_scissor)(int,int,int,int);
struct Fit {float k;int ox,oy;};
inline Fit fit(int rw,int rh){
    float k=rw>0&&rh>0?(rw*LockH<=rh*LockW?float(rw)/LockW:float(rh)/LockH):1.f;
    int w=int(LockW*k+.5f),h=int(LockH*k+.5f);return {k,(rw-w)/2,(rh-h)/2};
}
inline void drawable_size(int &w,int &h){
    static auto get=sdl_fn<void(__cdecl*)(void*,int*,int*)>("SDL_GL_GetDrawableSize");
    w=h=0;if(game_window&&get)get(game_window,&w,&h);
}
inline void window_size(int &w,int &h){
    static auto get=sdl_fn<void(__cdecl*)(void*,int*,int*)>("SDL_GetWindowSize");
    w=h=0;if(game_window&&get)get(game_window,&w,&h);
}
// a rectangle in the locked window's GL pixels -> the real framebuffer's (edges rounded, so neighbours still meet)
inline void map_rect(int &x,int &y,int &w,int &h){
    int dw,dh;drawable_size(dw,dh);if(dw<=0||dh<=0)return;
    Fit f=fit(dw,dh);auto at=[&](int v,int o){return o+int(v*f.k+(v>=0?.5f:-.5f));};
    int x0=at(x,f.ox),y0=at(y,f.oy),x1=at(x+w,f.ox),y1=at(y+h,f.oy);x=x0;y=y0;w=x1-x0;h=y1-y0;
}
inline void __stdcall hook_gl_viewport(int x,int y,int w,int h){if(display_locked)map_rect(x,y,w,h);real_gl_viewport(x,y,w,h);}
inline void __stdcall hook_gl_scissor(int x,int y,int w,int h){if(display_locked)map_rect(x,y,w,h);real_gl_scissor(x,y,w,h);}
// a point in the real window (the mouse) -> the locked window's
inline void to_locked(float &x,float &y){
    if(!display_locked)return;
    int ww,wh;window_size(ww,wh);if(ww<=0||wh<=0)return;
    Fit f=fit(ww,wh);x=(x-f.ox)/f.k;y=(y-f.oy)/f.k;
}
// the game's window size, its view and its GL setup, as after a resize: _gl_init_2d (0x402a90) then the 2D scale
// (0x40c430 with 0,0), and the view (0x472330, made to recompute on every copy alike by clearing its cache)
inline void apply_window_size(int w,int h){
    *(volatile int*)0x4d112c=w;*(volatile int*)0x4d1128=h;
    ((void(__cdecl*)())uintptr_t(0x402a90))();
    ((void(__cdecl*)(float,float))uintptr_t(0x40c430))(0.f,0.f);
    *(volatile int*)0x86db0c=0;*(volatile int*)0x86db08=0;
    ((int(__cdecl*)())uintptr_t(0x472330))();
}
inline int locked_drawable_w,locked_drawable_h;
inline void set_display_lock(bool on){
    if(on==display_locked||!game_window||!real_gl_viewport||!real_gl_scissor)return;
    if(on){lock_real_w=*(volatile int*)0x4d112c;lock_real_h=*(volatile int*)0x4d1128;}
    display_locked=on;
    drawable_size(locked_drawable_w,locked_drawable_h);
    if(on)apply_window_size(LockW,LockH);else apply_window_size(lock_real_w,lock_real_h);
    char t[120];snprintf(t,sizeof(t),"lockstep: display lock %s (the game's window %dx%d, the real one %dx%d)",on?"on":"off",
        *(volatile int*)0x4d112c,*(volatile int*)0x4d1128,lock_real_w,lock_real_h);log_line(t);
}
// the options save (0x474f20) stores the window size: the real one, never the locked one
inline float __cdecl saved_window_w(){return display_locked?float(lock_real_w):((float(__cdecl*)())uintptr_t(0x404e00))();}
inline float __cdecl saved_window_h(){return display_locked?float(lock_real_h):((float(__cdecl*)())uintptr_t(0x404e20))();}
// at the start of each draw: the real window resized (its events don't reach the game while locked) -> set the GL
// mapping up again; and the bars around the picture black (they keep old pictures otherwise)
inline void display_lock_draw(){
    if(!display_locked)return;
    int dw,dh;drawable_size(dw,dh);if(dw<=0||dh<=0)return;
    if(dw!=locked_drawable_w||dh!=locked_drawable_h){
        locked_drawable_w=dw;locked_drawable_h=dh;
        ((void(__cdecl*)())uintptr_t(0x402a90))();((void(__cdecl*)(float,float))uintptr_t(0x40c430))(0.f,0.f);
    }
    Fit f=fit(dw,dh);if(f.ox<=0&&f.oy<=0)return;
    static HMODULE gl=GetModuleHandleA("opengl32.dll");
    static auto get_i=(void(__stdcall*)(unsigned,int*))(void*)GetProcAddress(gl,"glGetIntegerv");
    static auto get_f=(void(__stdcall*)(unsigned,float*))(void*)GetProcAddress(gl,"glGetFloatv");
    static auto is_on=(uint8_t(__stdcall*)(unsigned))(void*)GetProcAddress(gl,"glIsEnabled");
    static auto enable=(void(__stdcall*)(unsigned))(void*)GetProcAddress(gl,"glEnable");
    static auto disable=(void(__stdcall*)(unsigned))(void*)GetProcAddress(gl,"glDisable");
    static auto clear_color=(void(__stdcall*)(float,float,float,float))(void*)GetProcAddress(gl,"glClearColor");
    static auto clear=(void(__stdcall*)(unsigned))(void*)GetProcAddress(gl,"glClear");
    if(!get_i||!get_f||!is_on||!enable||!disable||!clear_color||!clear)return;
    int box[4];float cc[4];get_i(0x0C10,box);get_f(0x0C22,cc);bool sc=is_on(0x0C11); // SCISSOR_BOX, COLOR_CLEAR_VALUE, SCISSOR_TEST
    enable(0x0C11);real_gl_scissor(0,0,dw,dh);clear_color(0,0,0,1);clear(0x4000);
    clear_color(cc[0],cc[1],cc[2],cc[3]);real_gl_scissor(box[0],box[1],box[2],box[3]);if(!sc)disable(0x0C11);
}
inline bool install_display_lock(){
    real_gl_viewport=(void(__stdcall*)(int,int,int,int))patch_import("OPENGL32.DLL","glViewport",(void*)hook_gl_viewport);
    real_gl_scissor=(void(__stdcall*)(int,int,int,int))patch_import("OPENGL32.DLL","glScissor",(void*)hook_gl_scissor);
    if(!real_gl_viewport||!real_gl_scissor)return false;
    struct Site{uint32_t at,was;void *ours;};
    const Site sites[]={{0x474f46,0x404e00,(void*)saved_window_w},{0x474f69,0x404e20,(void*)saved_window_h}};
    for(auto &x:sites){uint8_t *site=(uint8_t*)uintptr_t(x.at);int32_t rel;memcpy(&rel,site+1,4);if(site[0]!=0xE8||x.at+5+rel!=x.was)return false;}
    for(auto &x:sites){
        uint8_t *site=(uint8_t*)uintptr_t(x.at);DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        int32_t rel=int32_t(uint32_t(uintptr_t(x.ours))-(x.at+5));memcpy(site+1,&rel,4);
        VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    }
    return true;
}

// Real input the game must not see in lockstep (it differs per PC): keyboard, mouse, controllers, and the window
// events that differ (focus, the mouse entering or leaving, minimising). Keys still reach our own UI first.
inline int (*ui_key)(uint8_t *event); // online.cpp: dr_online_key
// after a shared run (lsnet::over): the clock keeps running locally, and this copy's own keyboard and mouse reach the
// game again, as before lockstep (its menus, the title and the lobby are its own)
inline bool pass_local;
inline bool hidden_in_lockstep(const uint8_t *e){
    uint32_t type;memcpy(&type,e,4);
    if(type>=0x300&&type<0x500)return true;
    if(type==0x200){uint8_t what=e[12];return what==2||(what>=7&&what<=13);}
    return false;
}
// TEST ONLY: called with each event the game gets while lockstep runs (null: off)
inline void (*event_trace)(const uint8_t *ev,bool ours);
inline int poll_event_inner(uint8_t *ev);
inline int __cdecl hook_poll_event(uint8_t *ev){
    bool ours=q_head!=q_tail;
    int got=poll_event_inner(ev);
    if(got&&ev&&event_trace&&clock_state.active)event_trace(ev,ours);
    return got;
}
inline int poll_event_inner(uint8_t *ev){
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
        if(display_locked&&type==0x200&&(ev[12]==5||ev[12]==6)){memcpy(&lock_real_w,ev+16,4);memcpy(&lock_real_h,ev+20,4);continue;}
        if(clock_state.active&&!pass_local&&hidden_in_lockstep(ev)){if(ui_key&&(type==0x300||type==0x301))ui_key(ev);continue;} // (keys only: the mouse feeds aim)
        return got;
    }
}
inline void display_unlock_if_done(){if(pass_local)set_display_lock(false);}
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
// The clock every copy starts from: the same on all of them (game code compares and stores tick values, so a
// per-copy base would put each copy's timers on its own numbers). 100,000,000 ms = 6,000,000 logic ticks: past
// any real session, and still exact as a float.
constexpr uint32_t BaseMs=HoldMs;
// the game's thread, for the RNG stubs (install_thread_rng)
inline volatile uint32_t rng_main_thread,rng_other_state=0x13579BDF;
inline void start_clock(int32_t start_time,uint32_t rng,uint32_t game_seed){
    auto &c=clock_state;
    // the game runs floor(ms*60/1000) - _logic_ticks updates per loop: with the base on the 50 ms grid (3 logic
    // ticks) and _logic_ticks set to match, every copy runs the same updates at the same frames
    const uint32_t base_ms=BaseMs,logic=base_ms/50*3;
    *(volatile uint32_t*)0x530360=logic; // _logic_ticks
    *(volatile uint32_t*)0x530364=logic; // _time_ticks
    // when the current main state began, in update counts (0x530320, reset just below): set before the sync, a few
    // updates apart on each copy (how long the "continue" took to reach the load), and timed state changes (event
    // popups) count from it
    *(volatile uint32_t*)0x86ca74=0; // _main_state_timestamp
    // "seconds since the game started" (_mad_seconds, the script word mad-seconds) is the clock minus a start time
    // read at boot: pinned so it reads the same on every copy (a minute in at the sync)
    *(volatile double*)0x530358=double(base_ms)/1000.0-60.0; // _start_seconds
    *(volatile double*)0x530348=0.0;                         // _demo_seconds
    // the run's own RNG (_game_rnd...): drawn from the main RNG at _game_init, before the sync, and the load
    // doesn't restore it
    *(volatile uint32_t*)0x9d6280=game_seed;
    *(volatile uint32_t*)0x9d6284=game_seed;
    skip_batch=1;
    // the game's update counters run from boot and the load doesn't reset them; game code keys off them (e.g. the
    // road's exhaust particles every 4th update: [0x530320]&3), so each copy would be on its own phase
    *(volatile uint32_t*)0x530320=0;
    *(volatile uint8_t*)0x9526e9=0;
    // keys typed before the sync wait in the game's key buffer until a menu reads them (the game-over slot picker
    // does): empty it and the input event ring, or one copy picks a different choice than the others
    ((void (__cdecl *)())(uintptr_t)0x4042b0)(); // _input_clear_buffer (_keybuf and _inkey)
    *(volatile uint32_t*)0x529304=0;*(volatile uint32_t*)0x529308=0; // _read_pos, _write_pos
    memset((void*)uintptr_t(0x529320),0,0x7000); // _events (0x400 entries of 0x1c bytes)
    c.base_ms=base_ms;c.start_time=start_time;c.frame=0;c.calls=0;c.main_thread=GetCurrentThreadId();rng_main_thread=c.main_thread;
    particle_rng=ParticleSeed;
    QueryPerformanceFrequency(&c.freq);QueryPerformanceCounter(&c.t0);
    *(volatile uint32_t*)RngState=rng;
    {uint16_t cw;__asm__ volatile("fnstcw %0":"=m"(cw));fpu_seen=cw==PinnedFpu?0:cw;fpu_fixes=0;pin_fpu();fpu_fixes=0;}
    c.active=true;
    set_display_lock(true);
    // every copy gets the same single "focus gained" now (real focus changes differ per PC and are hidden in
    // lockstep, and the game pauses the road when it thinks it lost focus)
    static auto window_id=(uint32_t(__cdecl*)(void*))GetProcAddress(GetModuleHandleA("SDL2.dll"),"SDL_GetWindowID");
    Event e=event(0x200,virtual_ms());uint32_t id=game_window&&window_id?window_id(game_window):1;memcpy(e.b+8,&id,4);e.b[12]=12;push(e);
}

// _mad_run's update loop top (0x404f70: mov eax,[0x530320], 5 bytes) jumps to a stub that, while skip_batch is
// set, goes straight to the loop's `sub ebx,1; jne` (0x404fbb): no events, update, or counters for the rest of the
// batch the sync happened in.
inline bool install_batch_skip(){
    uint8_t *site=(uint8_t*)0x404f70;
    static const uint8_t want[5]={0xA1,0x20,0x03,0x53,0x00};
    if(memcmp(site,want,5))return false;
    uint8_t *stub=(uint8_t*)VirtualAlloc(nullptr,64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);
    if(!stub)return false;
    auto rel=[](uint8_t *at,uint32_t to){int32_t r=int32_t(to-uint32_t(uintptr_t(at)+5));memcpy(at+1,&r,4);};
    uint8_t *q=stub;
    q[0]=0x80;q[1]=0x3D;uint32_t flag=uint32_t(uintptr_t(&skip_batch));memcpy(q+2,&flag,4);q[6]=0;q+=7; // cmp byte [skip_batch],0
    q[0]=0x75;q[1]=10;q+=2;                                  // jne skip
    memcpy(q,want,5);q+=5;                                   // mov eax,[0x530320]
    q[0]=0xE9;rel(q,0x404f75);q+=5;                          // jmp back
    q[0]=0xE9;rel(q,0x404fbb);q+=5;                          // skip: jmp to the loop's count-down
    DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    site[0]=0xE9;rel(site,uint32_t(uintptr_t(stub)));
    VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    return true;
}

// Drawing uses the game's RNG too (e.g. the event choice buttons' wobble, drawn from _state_render), and what a
// draw does can differ per copy, so the game RNG would drift between copies. Both _state_render calls in _mad_run
// (0x4050d8, 0x4050f3) go through render_with_own_rng: the draw gets its own RNG state, the game's is put back.
inline uint32_t render_rng=0x2545F491;inline volatile bool in_render;
inline void (*render_hook)(bool after); // (TEST ONLY: ls_rooms.h's particle check)
inline void __cdecl render_with_own_rng(){
    auto game=*(volatile uint32_t*)RngState;
    if(clock_state.active)*(volatile uint32_t*)RngState=render_rng;
    display_lock_draw();
    if(render_hook)render_hook(false);
    in_render=true;((void(__cdecl*)())uintptr_t(0x406a60))();in_render=false; // _state_render
    if(render_hook)render_hook(true);
    if(clock_state.active)pin_fpu();
    if(clock_state.active){render_rng=*(volatile uint32_t*)RngState;*(volatile uint32_t*)RngState=game;}
}
inline bool install_render_rng(){
    for(uint32_t at:{0x4050d8u,0x4050f3u}){
        uint8_t *site=(uint8_t*)uintptr_t(at);int32_t rel;memcpy(&rel,site+1,4);
        if(site[0]!=0xE8||at+5+rel!=0x406a60)return false;
    }
    for(uint32_t at:{0x4050d8u,0x4050f3u}){
        uint8_t *site=(uint8_t*)uintptr_t(at);DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        int32_t rel=int32_t(uint32_t(uintptr_t(&render_with_own_rng))-(at+5));memcpy(site+1,&rel,4);
        VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    }
    return true;
}

// The Scratch film effect (an option, 0x477b10) is run from the game's update and draws from the game's RNG, so a
// copy with Scratch on drew more numbers than one with it off and the copies split (zombies spawned elsewhere). Both
// calls (0x4576dd, 0x458202) go through here: in lockstep the effect gets its own RNG state.
inline uint32_t effect_rng=0x6C078965;
inline void __cdecl scratch_with_own_rng(int arg){
    auto game=*(volatile uint32_t*)RngState;
    if(clock_state.active)*(volatile uint32_t*)RngState=effect_rng;
    ((void(__cdecl*)(int))uintptr_t(0x477b10))(arg);
    if(clock_state.active){effect_rng=*(volatile uint32_t*)RngState;*(volatile uint32_t*)RngState=game;}
}
// The particles' update (_particles_update, in the game's update) draws from the game's RNG too: rain splashing near
// someone, smoke, blood and guts bits, kicked things. The pool is the same on every copy while they agree (the game's
// update makes the particles; a draw only stamps +008, the tick it was drawn), but once anything splits the copies
// the pools differ, and their draws keep pushing the game's numbers apart: a correction (ls_sync.h) can't heal that
// (a heavy-rain test split again 65 frames after every correction, the rest of the run). In lockstep the particles
// get their own RNG state, the same seed on every copy at the sync (so still the same particles while the copies
// agree), and the game's word is put back after. All three calls go through here.
inline void __cdecl particles_with_own_rng(){
    static const bool old_way=getenv("DRTC_TEST_PARTICLES_GAME_RNG")!=nullptr; // TEST ONLY: the game's RNG, as before
    const bool own=clock_state.active&&!old_way;
    auto game=*(volatile uint32_t*)RngState;
    if(own)*(volatile uint32_t*)RngState=particle_rng;
    ((void(__cdecl*)())uintptr_t(0x41f140))(); // _particles_update
    if(own){particle_rng=*(volatile uint32_t*)RngState;*(volatile uint32_t*)RngState=game;}
}
inline bool install_particle_rng(){
    struct Site{uint32_t at;uint8_t op;}; // _main_particles_update's jmp, _update's (0x46d730) call, _update's (0x487dd0) jmp
    static const Site sites[]={{0x47d180,0xE9},{0x46dae7,0xE8},{0x487dfc,0xE9}};
    for(auto &x:sites){uint8_t *site=(uint8_t*)uintptr_t(x.at);int32_t rel;memcpy(&rel,site+1,4);if(site[0]!=x.op||x.at+5+rel!=0x41f140)return false;}
    for(auto &x:sites){
        uint8_t *site=(uint8_t*)uintptr_t(x.at);DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        int32_t rel=int32_t(uint32_t(uintptr_t(&particles_with_own_rng))-(x.at+5));memcpy(site+1,&rel,4);
        VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    }
    return true;
}
inline bool install_effect_rng(){
    for(uint32_t at:{0x4576ddu,0x458202u}){uint8_t *site=(uint8_t*)uintptr_t(at);int32_t rel;memcpy(&rel,site+1,4);if(site[0]!=0xE8||at+5+rel!=0x477b10)return false;}
    for(uint32_t at:{0x4576ddu,0x458202u}){
        uint8_t *site=(uint8_t*)uintptr_t(at);DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        int32_t rel=int32_t(uint32_t(uintptr_t(&scratch_with_own_rng))-(at+5));memcpy(site+1,&rel,4);
        VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    }
    return true;
}

// Continuing a run rebuilds the script VM (_script_init) a few frames before the load handler (the sync), and the
// game's startup scripts read the RNG and the clock: each copy's own values then, so script variables would differ
// for the whole run. When init_pin says a lockstep load is coming, the rebuild runs on a pinned RNG and a held
// clock. All five calls of _script_init go through here.
inline bool (*init_pin)();
inline int __cdecl script_init_pinned(){
    bool pin=init_pin&&init_pin();
    if(pin){*(volatile uint32_t*)RngState=0xC0FFEE;*(volatile double*)0x530358=double(HoldMs)/1000.0-60.0;init_hold=true;} // _start_seconds
    int r=((int(__cdecl*)())uintptr_t(0x490060))(); // _script_init
    init_hold=false;
    return r;
}
inline bool install_script_init_pin(){
    static const uint32_t sites[]={0x479cca,0x47a094,0x47a0b2,0x47cf21,0x4902f9};
    for(uint32_t at:sites){uint8_t *site=(uint8_t*)uintptr_t(at);int32_t rel;memcpy(&rel,site+1,4);if(site[0]!=0xE8||at+5+rel!=0x490060)return false;}
    for(uint32_t at:sites){
        uint8_t *site=(uint8_t*)uintptr_t(at);DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        int32_t rel=int32_t(uint32_t(uintptr_t(&script_init_pinned))-(at+5));memcpy(site+1,&rel,4);
        VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    }
    return true;
}

// The sound effects are made on the audio thread, and some draw from the game's RNG (_crunch_effect, ...): at
// real-time moments, so the game's numbers would shift by a different amount on each copy. Every load and store
// of the RNG word in the RNG functions goes through a stub: the game's thread uses the game's word, any other
// thread its own (sound only needs noise).
// TEST ONLY (DRTC_TEST_RNG_TRACE=frame): every game-thread RNG draw during frames frame-1..frame+1 is logged with
// the code addresses on the stack, so two copies' logs show which code drew a different number of times.
inline volatile bool rng_trace_on;inline uint32_t rng_trace_frame;inline char rng_trace_buf[1<<18];inline size_t rng_trace_len;
// TEST ONLY (DRTC_TEST_RNG_RING): every game-thread draw, all the time, into a ring (the last 1 MB of them); each copy
// writes it out at its first split report (ls_sync.h), so a rare split's two files show which code drew differently
inline bool rng_ring_on;inline char rng_ring[1<<20];inline size_t rng_ring_at;inline bool rng_ring_full;
inline void rng_ring_line(const uint32_t *p){
    char line[200];int n=snprintf(line,150,"f%u r%08x:",clock_state.frame,*(volatile uint32_t*)RngState);int found=0;
    for(int i=8;i<72&&found<8&&n<190;i++)if(p[i]>=0x401000&&p[i]<0x4d0000){n+=snprintf(line+n,size_t(198-n)," %x",p[i]);found++;}
    line[n++]=10;
    for(int i=0;i<n;i++){rng_ring[rng_ring_at++]=line[i];if(rng_ring_at==sizeof(rng_ring)){rng_ring_at=0;rng_ring_full=true;}}
}
inline void __cdecl rng_trace(const uint32_t *p){
    if(rng_ring_on&&GetCurrentThreadId()==rng_main_thread)rng_ring_line(p);
    if(!rng_trace_on||GetCurrentThreadId()!=rng_main_thread||rng_trace_len>sizeof(rng_trace_buf)-200)return;
    char *o=rng_trace_buf+rng_trace_len;int n=snprintf(o,200,"rng f%u r%08x:",rng_trace_frame,*(volatile uint32_t*)RngState);int found=0;
    for(int i=8;i<72&&found<8;i++)if(p[i]>=0x401000&&p[i]<0x4d0000){n+=snprintf(o+n,200-n," %x",p[i]);found++;}
    o[n++]=10;rng_trace_len+=size_t(n);
}
inline bool install_thread_rng(){
    struct Site{uint32_t at;uint8_t kind;}; // kind: 0 imul edx load (10), 1 imul ebp load (10), 2 store eax (5), 3 store edx (6)
    static const Site sites[]={{0x405be0,0},{0x405c04,2},{0x405c10,0},{0x405c47,2},{0x405cd3,0},{0x405cfb,2},{0x405d70,0},
        {0x405d94,2},{0x405e10,0},{0x405e3d,2},{0x405f5b,0},{0x405f84,2},{0x405fe4,1},{0x40600d,3}};
    static const uint8_t want[4][10]={{0x69,0x15,0x60,0x7f,0x56,0x00,0x6d,0x4e,0xc6,0x41},{0x69,0x2d,0x60,0x7f,0x56,0x00,0x6d,0x4e,0xc6,0x41},
        {0xa3,0x60,0x7f,0x56,0x00},{0x89,0x15,0x60,0x7f,0x56,0x00}};
    static const int len[4]={10,10,5,6};
    for(auto &x:sites)if(memcmp((void*)uintptr_t(x.at),want[x.kind],len[x.kind]))return false;
    uint8_t *buf=(uint8_t*)VirtualAlloc(nullptr,1024,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);if(!buf)return false;
    rng_main_thread=GetCurrentThreadId();
    const uint32_t mainc=uint32_t(uintptr_t(&rng_main_thread)),other=uint32_t(uintptr_t(&rng_other_state)),word=RngState,K=0x41c64e6d;
    uint8_t *q=buf;uint8_t *stub[4];
    auto b=[&](std::initializer_list<uint8_t> l){for(uint8_t v:l)*q++=v;};
    auto d=[&](uint32_t v){memcpy(q,&v,4);q+=4;};
    for(int k=0;k<2;k++){ // loads: imul r,[word or other],K ; r = edx (k 0) or ebp (k 1)
        uint8_t m=k?0x2d:0x15;stub[k]=q;
        rng_ring_on=getenv("DRTC_TEST_RNG_RING")!=nullptr;
        if(getenv("DRTC_TEST_RNG_TRACE")||rng_ring_on){ // pushad; push esp; call rng_trace; add esp,4; popad
            b({0x60,0x54,0xb8});d(uint32_t(uintptr_t(&rng_trace)));b({0xff,0xd0,0x83,0xc4,0x04,0x61});
        }
        b({0x64,0x8b,m,0x24,0,0,0});b({0x3b,m});d(mainc);b({0x75,11}); // mov r,fs:[24h]; cmp r,[main]; jne other
        b({0x69,m});d(word);d(K);b({0xc3});                                // imul r,[word],K; ret
        b({0x69,m});d(other);d(K);b({0xc3});                               // other: imul r,[other],K; ret
    }
    stub[2]=q; // store eax, flags kept: pushfd; push edx; mov edx,fs:[24h]; cmp edx,[main]; pop edx; jne other; popfd; mov [word],eax; ret; other: popfd; mov [other],eax; ret
    b({0x9c,0x52,0x64,0x8b,0x15,0x24,0,0,0,0x3b,0x15});d(mainc);b({0x5a,0x75,7,0x9d,0xa3});d(word);b({0xc3,0x9d,0xa3});d(other);b({0xc3});
    stub[3]=q; // store edx, flags kept (eax as the scratch)
    b({0x9c,0x50,0x64,0xa1,0x24,0,0,0,0x3b,0x05});d(mainc);b({0x58,0x75,8,0x9d,0x89,0x15});d(word);b({0xc3,0x9d,0x89,0x15});d(other);b({0xc3});
    for(auto &x:sites){
        uint8_t *site=(uint8_t*)uintptr_t(x.at);DWORD old;if(!VirtualProtect(site,len[x.kind],PAGE_EXECUTE_READWRITE,&old))return false;
        site[0]=0xe8;int32_t rel=int32_t(uint32_t(uintptr_t(stub[x.kind]))-(x.at+5));memcpy(site+1,&rel,4);
        for(int i=5;i<len[x.kind];i++)site[i]=0x90;
        VirtualProtect(site,len[x.kind],old,&old);FlushInstructionCache(GetCurrentProcess(),site,len[x.kind]);
    }
    return true;
}

// Once, at dr_online_start (before the game opens controllers): the import hooks. Each passes straight through
// until lockstep starts.
inline bool install_clock(){
    real_get_ticks=(uint32_t(__cdecl*)())patch_import("SDL2.dll","SDL_GetTicks",(void*)hook_get_ticks);
    real_swap_window=(void(__cdecl*)(void*))patch_import("SDL2.dll","SDL_GL_SwapWindow",(void*)hook_swap_window);
    real_time=(int32_t(__cdecl*)(int32_t*))patch_import("msvcrt.dll","time",(void*)hook_time);
    real_clock=(int32_t(__cdecl*)())patch_import("msvcrt.dll","clock",(void*)hook_clock);
    return install_batch_skip()&&install_render_rng()&&install_effect_rng()&&install_particle_rng()&&install_display_lock()&&install_script_init_pin()&&install_thread_rng()&&real_get_ticks&&real_swap_window&&real_time&&real_clock;
}

}
