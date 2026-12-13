// Separate rooms (lockstep; the owner's wish: anyone goes into any room on their own, nobody waits on the leader).
// The game is built for one shared screen: only the leader (seat _leader 0x9e223c of the team slots 0x9e20e8) opens
// doors, the shown room (_game.view 0x9d6294) is the leader's, and a teammate off it or off the screen is played by
// the follower AI and pulled back to the leader after a second (_human_input; mission-events.df event-buddy-offmap).
// Every room is simulated every frame (_game_update_things), so all that's missing is whose room it is. Here, while a
// player's own survivor is updated, they are the leader, their room is the shown one and the camera is on them; the
// same for the things in a room other than the shown one that a player is in (its zombies chase them, its helpers
// stay with them). Everything is put back right after (as the main mod's with_owner does for its guests). Doors then
// work for everyone the game's own way: the room behind is made and its leave/enter scripts run; only the shown
// room's lighting and particles stay as they were. It reads only the synced game state, at the same points of the
// frame on every copy. Each PC then draws its own player's room (draw_begin, from lsview in ls_net.h).
// DRTC_LS_ONE_ROOM=1: the game's own way (everyone in the leader's room).
namespace lsrooms {
constexpr uintptr_t Lead=0x9e223c,Team=0x9e20e8,View=0x9d6294,Camera=0xa10340;
// the leader's character (_human_update makes the leader slot hold this character's survivor: it moves with the lead)
constexpr uintptr_t LeadChar=0x9e2238;
// the shown room's lighting: all that _game_update_lighting (_game_daylight_scale, _timelight_update, _tint_update)
// reads and sets, but the game time: _game's lighting fields (0x9d62b8), and the room's time-of-day keys (_timelight:
// _init, _tl_sel, _tl_i, the keys _tl 0x7d1d60..0x7d2000) that _timelight_default and the room's scripts set on the way in
constexpr uintptr_t LightA=0x9d62b8,LightB=0x7d1d40;constexpr size_t LightAN=0xb8,LightBN=0x2c0;
// _particles_init's block (counts from 0x6e3dc0, the particles at 0x6e3de0): particles are made in the shown room only
constexpr uintptr_t Particles=0x6e3dc0;constexpr size_t ParticlesN=0x20+0x3a000;
struct Light{uint8_t a[LightAN],b[LightBN];};
static void light_get(Light &l){memcpy(l.a,(const void*)LightA,LightAN);memcpy(l.b,(const void*)LightB,LightBN);}
static void light_set(const Light &l){memcpy((void*)LightA,l.a,LightAN);memcpy((void*)LightB,l.b,LightBN);}
static Light seen[200];static bool have_seen[200]; // each room's lighting as the game last set it (to draw it)
static uint32_t swaps[4]; // (tests: swaps per seat, read by ls_safe.h's room log)
static int depth,real_lead,real_view;static bool relight;static Light shown_light;static uint8_t *particles_kept;
static const bool off=getenv("DRTC_LS_ONE_ROOM")!=nullptr;
static bool running(){return !off&&lsnet::active&&!lsnet::over;}
static int lead(){if(depth)return real_lead;int i=*(volatile int*)Lead;return i>=0&&i<4?i:0;}
static uint8_t *thing_of(int k){return *(uint8_t**)uintptr_t(Team+4*k);}
// a player with a room of their own: in the run, alive, not safe (hidden, ls_safe.h) and not in the car
static bool roaming(int k){
    if(k<0||k>=lsnet::players||k>=4||lsnet::left_at[k]||ls_safe_kind(k))return false;
    auto t=thing_of(k);return t&&!FN(0x45d0f0,int,const uint8_t*)(t)&&!*(const uint16_t*)(t+0x54)&&t[4]<200; // (_human_is_dead)
}
// the seat a thing is updated as (-1: the game's own way): a player's own survivor (not the leader's), or a thing in
// a room other than the shown one with a player in it (the lowest seat there)
static int owner(const uint8_t *t){
    if(!t||!running())return -1;
    const int l=lead();
    for(int k=0;k<lsnet::players&&k<4;k++)if(thing_of(k)==t)return k!=l&&roaming(k)?k:-1;
    if(t[4]==*(volatile int*)View)return -1;
    for(int k=0;k<lsnet::players&&k<4;k++)if(k!=l&&roaming(k)&&thing_of(k)[4]==t[4])return k;
    return -1;
}
struct Swap{int lead,view,chara;float cam[9];};
// before a thing's update (mission_game.h with_owner: its actions, a zombie's timers, a link followed): true if
// swapped, and end() must follow
static bool begin(uint8_t *t,Swap &s){
    const int k=owner(t);if(k<0)return false;
    auto me=thing_of(k);
    if(depth&&*(volatile int*)Lead==k&&*(volatile int*)View==me[4])return false; // (already: a link followed in their update)
    s.lead=*(volatile int*)Lead;s.view=*(volatile int*)View;s.chara=*(volatile int*)LeadChar;memcpy(s.cam,(const void*)Camera,sizeof(s.cam));
    if(!depth){real_lead=lead();real_view=s.view;}
    depth++;swaps[k]++;
    *(volatile int*)Lead=k;*(volatile int*)View=me[4];*(volatile int*)LeadChar=*(const int*)(me+0x148);memcpy((void*)Camera,me+0x2c,8);
    return true;
}
static void end(const Swap &s){
    *(volatile int*)Lead=s.lead;*(volatile int*)View=s.view;*(volatile int*)LeadChar=s.chara;memcpy((void*)Camera,s.cam,sizeof(s.cam));
    if(--depth==0&&relight){light_set(shown_light);relight=false;}
}
// _game_follow_link's switch to the room behind the door, for the leader. A player in a swap: the game's own switch
// (the old room's leave and the new room's enter scripts, the new room's lighting kept to draw it), then the shown
// room's particles back, and its lighting at the swap's end.
static void __cdecl switch_map(int room){
    if(!depth||room<0||room>=200){
        FN(0x4548f0,void,int)(room);
        if(room>=0&&room<200){light_get(seen[room]);have_seen[room]=true;}
        return;
    }
    const int k=*(volatile int*)Lead,from=*(volatile int*)View;
    if(!relight){light_get(shown_light);relight=true;}
    if(!particles_kept)particles_kept=(uint8_t*)malloc(ParticlesN);
    if(particles_kept)memcpy(particles_kept,(const void*)Particles,ParticlesN);
    FN(0x4548f0,void,int)(room);
    light_get(seen[room]);have_seen[room]=true;
    if(particles_kept)memcpy((void*)Particles,particles_kept,ParticlesN);
    char m[140];snprintf(m,sizeof(m),"lockstep rooms: player %d goes from room %d into room %d (the shown room stays %d)",k+1,from,room,real_view);log_line(m);
}
// Sounds and particles (each PC's own; nothing in the simulation reads them back). The game makes them in the shown
// room only, which during a swap is the player's. Each is tagged with its room: a particle with the shown room when
// it's made, a sound with the room of the thing whose update made it (sound_room, set around each update by
// mission_game.h's with_owner). This PC hears only its own player's room and draws only its particles, as the game
// does for its one screen. Whether a sound or particle is made stays as the game decides, the same on every copy.
constexpr uintptr_t ParticleArr=0x6e3de0,Fx=0x6a8180,FxMax=0x4d1050;constexpr int ParticleMax=1024,ParticleSize=0xe8,FxSize=0xa8;
static uint8_t particle_room[ParticleMax],fx_room[256];static int sound_room=255;
static uint32_t muted,hid; // (tests: sounds silenced, particles skipped)
// the room this PC hears: the one it draws (draw_begin: its player's own, or the shown one: watching, safe, in the car,
// dead), so what's heard always goes with what's seen
static int heard=-1;
static int my_room(){return heard>=0&&heard<200?heard:*(volatile int*)View;}
// _particle_new, from _particle_effect_flash and _particle_effect_sprite
static uint8_t *__cdecl particle_new(){
    auto p=FN(0x41efc0,uint8_t*,void)();const uintptr_t a=uintptr_t(p);
    if(a>=ParticleArr&&a<ParticleArr+ParticleMax*ParticleSize){const int v=*(volatile int*)View;particle_room[(a-ParticleArr)/ParticleSize]=uint8_t(v>=0&&v<200?v:255);}
    return p;
}
// _new_effect_ex (effect in eax, its flag in edx, priority in cl; the slot back in eax), from _synth_effect_ex
static int __attribute__((regparm(3))) new_effect(int a,int d,int c){
    const int r=((int(__attribute__((regparm(3)))*)(int,int,int))uintptr_t(0x408e10))(a,d,c);
    if(r>=0&&r<256)fx_room[r]=uint8_t(sound_room);
    return r;
}
// the walking frame's _sound_effects_post_all: this frame's new sounds (flag +0x10) from another room are silent here
static void __cdecl post_sounds(){
    if(running()){
        const int mine=my_room(),n=std::min(int(*(volatile int*)FxMax),256);
        for(int i=0;i<n;i++){auto fx=(uint8_t*)uintptr_t(Fx+i*FxSize);if(*(int*)(fx+0x10)&&fx_room[i]!=255&&fx_room[i]!=mine){*(float*)(fx+0x3c)=0;muted++;}}
    }
    FN(0x4affe0,void,void)();
}
// while this PC draws: the particles of other rooms are skipped (their id negative: _particles_draw_ex skips those),
// only living ones (a free slot could be taken while drawing), and put back right after
static int hidden_n;static uint16_t hidden_at[ParticleMax];static int hidden_id[ParticleMax];
static void hide_particles(int room){
    hidden_n=0;
    for(int i=0;i<ParticleMax;i++){
        auto p=(uint8_t*)uintptr_t(ParticleArr+i*ParticleSize);const int id=*(int*)p;
        if(id<0||!*(int*)(p+0xd4)||particle_room[i]==255||particle_room[i]==room)continue;
        *(int*)p=~id;hidden_at[hidden_n]=uint16_t(i);hidden_id[hidden_n++]=id;hid++;
    }
}
static void show_particles(){
    for(int j=0;j<hidden_n;j++){auto p=(int*)uintptr_t(ParticleArr+hidden_at[j]*ParticleSize);if(*p==~hidden_id[j])*p=hidden_id[j];}
    hidden_n=0;
}
// drawing (lsview, ls_net.h): this PC's player in a room other than the shown one: that room, its map and its
// lighting for the draw (its keys as the game last set them, worked out for the time now as the game does each frame
// for the shown room; a room never shown: the game's default keys for it), put back right after
static struct{bool on;int view,map;Light light;}drawn;
static void test_light_log(int room,int shown){ // TEST ONLY (DRTC_TEST_ROOM_LOG): the lighting this PC draws with, every 2 s
    static const bool on=getenv("DRTC_TEST_ROOM_LOG")!=nullptr;if(!on)return;
    static DWORD last;const DWORD now=GetTickCount();if(now-last<2000)return;last=now;
    auto f=[](uintptr_t a){return *(volatile float*)a;};
    char m[240];snprintf(m,sizeof(m),"test: draw room %d (shown %d): lighting radius %d (%.2f) gloom %.2f bright %.2f over %d near %.3f %.3f %.3f far %.3f %.3f %.3f",
        room,shown,*(volatile int*)0x9d62c8,f(0x9d62bc),f(0x9d62c0),f(0x9d62c4),*(volatile int*)0x9d62cc,f(0x9d62d0),f(0x9d62d4),f(0x9d62d8),f(0x9d62dc),f(0x9d62e0),f(0x9d62e4));
    log_line(m);
}
static void draw_begin(const uint8_t *mine){
    drawn.on=false;
    const int v=*(volatile int*)View;
    if(v>=0&&v<200){light_get(seen[v]);have_seen[v]=true;} // (the shown room's, as it is now)
    heard=mine&&mine[4]<200?mine[4]:v;
    if(running())hide_particles(heard);
    if(!mine||!running()||mine[4]==v||mine[4]>=200){if(running())test_light_log(v,v);return;}
    drawn.on=true;drawn.view=v;drawn.map=FN(0x47d310,int,void)();light_get(drawn.light);
    *(volatile int*)View=mine[4];FN(0x47d2e0,int,int)(mine[4]);
    if(have_seen[mine[4]])light_set(seen[mine[4]]);else *(volatile int*)LightB=0; // (_init 0: _timelight_default first)
    FN(0x4488a0,void,void)(); // _game_update_lighting
    test_light_log(mine[4],v);
}
// the walking frame's _map_reset_dynamic_light (the lights things give off, added again by each frame's updates): the
// game clears the selected (shown) room's only, so in a room a player is in away from it, the lights would pile up
// frame on frame (a room lit flat). Clears every player's room too. (Drawing only: nothing in the simulation reads them.)
static void __cdecl reset_lights(){
    FN(0x47db90,void,void)();
    if(!running())return;
    const int sel=FN(0x47d310,int,void)(),n=*(volatile int*)0x9e04e0;int done[5]={sel},nd=1;
    for(int k=0;k<lsnet::players&&k<4;k++){
        auto t=thing_of(k);if(!t||t[4]>=n||t[4]>=200)continue;
        bool again=false;for(int j=0;j<nd;j++)if(done[j]==t[4])again=true;
        if(again)continue;done[nd++]=t[4];
        FN(0x47d2e0,int,int)(t[4]);FN(0x47db90,void,void)();
    }
    if(nd>1)FN(0x47d2e0,int,int)(sel);
}
static void draw_end(){
    show_particles();
    if(!drawn.on)return;drawn.on=false;
    light_set(drawn.light);FN(0x47d2e0,int,int)(drawn.map);*(volatile int*)View=drawn.view;
}
static void reset(){heard=-1;memset(have_seen,0,sizeof(have_seen));memset(particle_room,255,sizeof(particle_room));memset(fx_room,255,sizeof(fx_room));sound_room=255;depth=0;relight=false;}
static bool patch_call(uint32_t site,uint32_t expect,const void *to,const char *what){
    auto p=(uint8_t*)uintptr_t(site);int32_t rel;memcpy(&rel,p+1,4);
    if(p[0]!=0xE8||site+5+rel!=expect){char m[120];snprintf(m,sizeof(m),"lockstep rooms: %s not found",what);log_line(m);return false;}
    DWORD old;if(!VirtualProtect(p,5,PAGE_EXECUTE_READWRITE,&old))return false;
    rel=int32_t(uint32_t(uintptr_t(to))-(site+5));memcpy(p+1,&rel,4);
    VirtualProtect(p,5,old,&old);FlushInstructionCache(GetCurrentProcess(),p,5);return true;
}
static void install(){
    static bool done;if(done)return;done=true;
    memset(particle_room,255,sizeof(particle_room));memset(fx_room,255,sizeof(fx_room));
    bool ok=patch_call(0x454c44,0x4548f0,(const void*)&switch_map,"the door's room switch"); // _game_follow_link
    ok&=patch_call(0x41f5b4,0x41efc0,(const void*)&particle_new,"particle (flash)");
    ok&=patch_call(0x41f8c0,0x41efc0,(const void*)&particle_new,"particle (sprite)");
    ok&=patch_call(0x4090cd,0x408e10,(const void*)&new_effect,"sound slot");
    ok&=patch_call(0x40911b,0x408e10,(const void*)&new_effect,"sound slot (2)");
    ok&=patch_call(0x4577d2,0x4affe0,(const void*)&post_sounds,"sound post"); // _update (walking)
    ok&=patch_call(0x457649,0x47db90,(const void*)&reset_lights,"light reset"); // _update (walking)
    log_line(!ok?"lockstep rooms: partly in":off?"lockstep rooms: in (off: DRTC_LS_ONE_ROOM)":"lockstep rooms: in");
}
}
static bool ls_rooms_draw(const uint8_t *t){return t&&lsrooms::running()&&t[4]<200;}
static bool ls_rooms_dead(const uint8_t *t){return t&&FN(0x45d0f0,int,const uint8_t*)(t);} // (_human_is_dead)
static void ls_rooms_draw_begin(const uint8_t *mine){lsrooms::draw_begin(mine);}
static void ls_rooms_draw_end(){lsrooms::draw_end();}
static void ls_rooms_install(){lsrooms::install();}
static void ls_rooms_reset(){lsrooms::reset();}
