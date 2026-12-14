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
// gone from the run as of the frame being played: the same on every copy. (left_at is set when the Leave arrives, to
// a frame still ahead, so for a few frames some copies would know and others not.)
static bool left_now(int k){return lsnet::gone(k,lockstep::clock_state.frame+1);}
// a player with a room of their own: in the run, alive, not safe (hidden, ls_safe.h) and not in the car
static bool roaming(int k){
    if(k<0||k>=lsnet::players||k>=4||left_now(k)||ls_safe_kind(k))return false;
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
static bool begin_seat(int k,Swap &s){
    auto me=thing_of(k);if(!me)return false;
    if(depth&&*(volatile int*)Lead==k&&*(volatile int*)View==me[4])return false; // (already: a link followed in their update)
    s.lead=*(volatile int*)Lead;s.view=*(volatile int*)View;s.chara=*(volatile int*)LeadChar;memcpy(s.cam,(const void*)Camera,sizeof(s.cam));
    if(!depth){real_lead=lead();real_view=s.view;}
    depth++;swaps[k]++;
    *(volatile int*)Lead=k;*(volatile int*)View=me[4];*(volatile int*)LeadChar=*(const int*)(me+0x148);memcpy((void*)Camera,me+0x2c,8);
    return true;
}
static bool begin(uint8_t *t,Swap &s){const int k=owner(t);return k>=0&&begin_seat(k,s);}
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
static uint32_t muted,hid,turned;static float turned_by; // (tests: sounds silenced, particles skipped, sounds turned to this PC's screen and by how much in all)
// the room this PC hears: the one it draws (draw_begin: its player's own, or the shown one: watching, safe, in the car,
// dead), so what's heard always goes with what's seen
static int heard=-1;
static int my_room(){return heard>=0&&heard<200?heard:*(volatile int*)View;}
// TEST ONLY (DRTC_TEST_PDRAW=1): the particles are simulation state (updated in the game's update, some draw from
// the game's RNG, gnome bits set off explosions), so the pool has to be the same on every PC. Logged: a draw that
// changes the pool (hashed before and after), and a particle made while drawing or off the game's thread.
static const bool pdraw=getenv("DRTC_TEST_PDRAW")!=nullptr;
static uint8_t *pool_before;static unsigned pdraw_logs,pdraw_draws,pdraw_made;
static void pdraw_callers(char *o,size_t n){
    uint32_t *sp=(uint32_t*)__builtin_frame_address(0);int k=0,found=0;
    for(int i=0;i<96&&found<8;i++)if(sp[i]>=0x401000&&sp[i]<0x4d0000){k+=snprintf(o+k,n-k," %x",sp[i]);found++;}
}
static void __cdecl pdraw_hook(bool after){
    if(!pdraw||!lsnet::active||lsnet::over)return;
    if(!pool_before)pool_before=(uint8_t*)malloc(ParticleMax*ParticleSize);if(!pool_before)return;
    if(!after){memcpy(pool_before,(const void*)ParticleArr,ParticleMax*ParticleSize);return;}
    // (+008: the tick a particle was last drawn, so no layer draws it twice; only the draw reads it)
    const uint8_t *now=(const uint8_t*)ParticleArr;
    auto same=[&](int i){const uint8_t *a=pool_before+i*ParticleSize,*b=now+i*ParticleSize;return !memcmp(a,b,8)&&!memcmp(a+12,b+12,ParticleSize-12);};
    int first=-1;for(int i=0;i<ParticleMax&&first<0;i++)if(!same(i))first=i;
    if(first<0)return;
    pdraw_draws++;if(pdraw_logs>=12)return;pdraw_logs++;
    char m[400];int k=snprintf(m,sizeof(m),"test: particles: the draw at frame %u changed the pool:",lockstep::clock_state.frame);int shown=0;
    for(int i=first;i<ParticleMax&&shown<4;i++){const uint8_t *a=pool_before+i*ParticleSize,*b=now+i*ParticleSize;if(same(i))continue;
        int w=0;while(w<ParticleSize/4&&(w==2||!memcmp(a+w*4,b+w*4,4)))w++;uint32_t x,y,u;memcpy(&x,a+w*4,4);memcpy(&y,b+w*4,4);memcpy(&u,b+0xd4,4);
        k+=snprintf(m+k,sizeof(m)-k," slot %d +%03x %08x->%08x (update %x)",i,w*4,x,y,u);shown++;}
    log_line(m);
}
// _particle_new, from _particle_effect_flash and _particle_effect_sprite
static uint8_t *__cdecl particle_new(){
    if(pdraw&&lsnet::active&&!lsnet::over&&(lockstep::in_render||GetCurrentThreadId()!=lockstep::rng_main_thread)){
        pdraw_made++;if(pdraw_logs<12){pdraw_logs++;char m[300];int k=snprintf(m,sizeof(m),"test: particles: one made %s at frame %u, callers",lockstep::in_render?"while drawing":"off the game's thread",lockstep::clock_state.frame);
            pdraw_callers(m+k,sizeof(m)-k);log_line(m);}}
    auto p=FN(0x41efc0,uint8_t*,void)();const uintptr_t a=uintptr_t(p);
    if(a>=ParticleArr&&a<ParticleArr+ParticleMax*ParticleSize){const int v=*(volatile int*)View;particle_room[(a-ParticleArr)/ParticleSize]=uint8_t(v>=0&&v<200?v:255);}
    return p;
}
// The car's menu (car-logic.df car-event: its lines are msgtickxy text, which is particles) while a player drives
// (ls_safe.h): the car's timer runs as the driver (mission_game.h thing_timer), so `player` is them, and the lines it
// makes are tagged with their seat: only their screen draws them (hide_particles). Made the same on every copy.
static int menu_seat=-1;static uint8_t menu_of[ParticleMax];static int menu_id[ParticleMax]; // (seat+1, 0: everyone's; the particle's id then)
static uint32_t menu_hid; // (tests: another player's menu lines skipped while drawing)
template<class A> static int as_driver(int k,A action){
    Swap s;auto me=thing_of(k);
    const bool on=me&&!(lead()==k&&*(volatile int*)View==me[4])&&begin_seat(k,s);
    const int was=menu_seat;menu_seat=k;
    const int r=action();
    menu_seat=was;if(on)end(s);return r;
}
// _game_float_text, from _word_xymsg (msgtickxy)
static uint8_t *__cdecl xymsg_text(const char *s,float x,float y,int n){
    auto p=FN(0x44f810,uint8_t*,const char*,float,float,int)(s,x,y,n);const uintptr_t a=uintptr_t(p);
    if(a>=ParticleArr&&a<ParticleArr+ParticleMax*ParticleSize){const int i=int((a-ParticleArr)/ParticleSize);menu_of[i]=uint8_t(menu_seat+1);menu_id[i]=*(const int*)p;}
    return p;
}
// _new_effect_ex (effect in eax, its flag in edx, priority in cl; the slot back in eax), from _synth_effect_ex
// How loud: _thing_vol (0x44fb00) and _pos_vol (0x44fb70) give K/(d*d+K) for a spot's distance d from the camera (K
// 10000 and 14400; 0 if it isn't in the shown room); a thing's sound is made only above 0.05 (_thing_sound_check: about
// 440 px), then its volume is multiplied by it. With a camera of their own per PC, a fight far from the leader's
// camera went unmade, and the leader's fights were loud on every PC. Now, the same on every copy (synced positions
// only), a spot is as loud as at the nearest living player in its room (or the camera); each PC then turns the new
// sound to how loud it is at its own screen (post_sounds), as the game would for that screen.
struct Src{float x,y,k,v;};
static Src pend,fx_src[256];static bool pend_on,fx_has[256];
static float vol_at(float x,float y,float k){
    auto at=[&](float cx,float cy){const float dx=x-cx,dy=y-cy,d=dx*dx+dy*dy;return 1.f-d/(d+k);};
    float v=at(*(volatile float*)Camera,*(volatile float*)(Camera+4));
    if(!running())return v;
    const int room=FN(0x47d310,int,void)();
    for(int j=0;j<lsnet::players&&j<4;j++){
        if(left_now(j)||ls_safe_kind(j))continue;
        auto t=thing_of(j);if(!t||t[4]!=room||FN(0x45d0f0,int,const uint8_t*)(t))continue; // (_human_is_dead)
        v=std::max(v,at(*(const float*)(t+0x2c),*(const float*)(t+0x30)));
    }
    pend={x,y,k,v};pend_on=true; // (for the sound about to be made)
    return v;
}
static float __cdecl thing_vol(const uint8_t *t){
    if(!t||FN(0x47d310,int,void)()!=*(volatile int*)View)return 0.f;
    return vol_at(*(const float*)(t+0x2c),*(const float*)(t+0x30),10000.f);
}
static float __cdecl pos_vol(float x,float y){
    if(FN(0x47d310,int,void)()!=*(volatile int*)View)return 0.f;
    return vol_at(x,y,14400.f);
}
static int __attribute__((regparm(3))) new_effect(int a,int d,int c){
    const int r=((int(__attribute__((regparm(3)))*)(int,int,int))uintptr_t(0x408e10))(a,d,c);
    if(r>=0&&r<256){fx_room[r]=uint8_t(sound_room);fx_has[r]=pend_on&&running();fx_src[r]=pend;}
    pend_on=false;
    return r;
}
// Screen shake, each PC its own. The game's (_main_rumble_camera 0x477870: amount 0xa1035c, decay 0xa10360) moves the
// shared camera with the game's dice (_main_update_camera), so it stays exactly as it is, the same on every copy. But
// a PC drawing from its own camera (lsview) showed no shake at all. Shakes made in this PC's own survivor's update (its
// shots, getting hit), or by other things in the room it shows, are kept here too and shake its own camera, with dice
// of its own (drawing only).
static const uint8_t *actor; // (the thing being updated: mission_game.h's with_owner)
static float shake,shake_decay,shake_at[2];static uint32_t shake_dice=0x9e3779b9u,shakes; // (shakes: tests)
static void __cdecl rumble(float amount,float decay){
    *(volatile float*)0xa10360=decay;*(volatile float*)0xa1035c=*(volatile float*)0xa1035c+amount; // (the game's own)
    if(!running()||!lsview::have)return; // (no own camera: the shared one shakes as the game's)
    bool mine=!actor?*(volatile int*)View==my_room():actor[4]==my_room();
    if(actor)for(int k=0;k<lsnet::players&&k<4;k++)if(thing_of(k)==actor)mine=k==lsnet::me; // (a survivor's: its player's)
    if(mine){shake+=amount;shake_decay=decay;shakes++;}
}
// The red flash when a player dies (_game 0x9d629c = 15 frames, set in _human_update for the leader, which a player is
// during their own update here; counted down each walking frame; drawn by _base_render): each PC flashes for its own
// player's death only (drawing only; the game's own counter is left as it is).
constexpr uintptr_t Flash=0x9d629c;static int flash,flash_drawn;static bool me_alive,flash_swapped;
static void flash_step(){
    auto t=thing_of(lsnet::me);const bool alive=lsnet::me>=0&&lsnet::me<4&&t&&!FN(0x45d0f0,int,const uint8_t*)(t);
    if(flash>0)flash--;
    // (dead, not gone: a player left behind by the car has no survivor any more, and didn't die)
    if(me_alive&&!alive&&t){flash=15;static const bool tl=getenv("DRTC_TEST_ROOM_LOG")!=nullptr;if(tl)log_line("test: this PC's player died: its own red flash");}
    me_alive=alive;
}
static void shake_step(){ // once a walking frame, as _main_update_camera: above 0.05, a random offset up to it, then it decays
    if(shake>0.05f){
        auto dice=[]{shake_dice^=shake_dice<<13;shake_dice^=shake_dice>>17;shake_dice^=shake_dice<<5;return (shake_dice>>8)*(1.f/16777216.f)*2.f-1.f;};
        shake_at[0]=dice()*shake;shake_at[1]=dice()*shake;shake*=shake_decay;
    }else{shake=0;shake_at[0]=shake_at[1]=0;}
}
// Rain: the game makes its drops (_rain_particle, around the camera, on the outdoor map 0) only while the shown room is
// room 0 (inline in the walking _update at 0x457c7c), with the game's dice. So with the leader indoors, a player out
// in the rain saw it stop. Then, the same on every copy (synced state only), the game's own rule runs here once a
// walking frame as that player (the lowest seat out there): view, map and camera theirs. Their drops are room 0's,
// so only the PCs drawing room 0 show them. (r = _game's rain 0x9d62b0: 3 and up, 45 drops a frame; else 15*r of
// them, rounded up; below one, one drop at 1 in (2-r)*5.)
static uint32_t rained; // (tests: drops made here)
static void rain(){
    if(*(volatile int*)View==0)return;
    int k=-1;for(int j=0;j<lsnet::players&&j<4&&k<0;j++)if(roaming(j)&&thing_of(j)[4]==0)k=j;
    if(k<0)return;
    const float r=*(volatile float*)0x9d62b0;int n=0;
    if(!(0.f>r)&&!(3.f>r))n=45;
    else if(!(0.f>r)&&15.f*r>=1.f){const float c=15.f*r;for(n=1;c>float(n);n++){}}
    else n=FN(0x405f50,int,int)(int((2.f-r)*5.f))?1:0; // _onein
    if(!n)return;
    auto me=thing_of(k);float cam[9];memcpy(cam,(const void*)Camera,sizeof(cam));const int view=*(volatile int*)View;
    *(volatile int*)View=0;const int map=FN(0x47d2e0,int,int)(0);memcpy((void*)Camera,me+0x2c,8);
    for(int i=0;i<n;i++)FN(0x445d30,void,void)(); // _rain_particle
    memcpy((void*)Camera,cam,sizeof(cam));FN(0x47d2e0,int,int)(map);*(volatile int*)View=view;
    rained+=n;
}
// the walking frame's _sound_effects_post_all: this frame's new sounds (flag +0x10) from another room are silent here
static void __cdecl post_sounds(){
    if(running()){
        const int mine=my_room(),n=std::min(int(*(volatile int*)FxMax),256);
        float lx=*(volatile float*)Camera,ly=*(volatile float*)(Camera+4); // (who hears: this PC's own screen, else the shared one)
        if(lsview::have){lx=lsview::x;ly=lsview::y;}
        for(int i=0;i<n;i++){
            auto fx=(uint8_t*)uintptr_t(Fx+i*FxSize);if(!*(int*)(fx+0x10))continue;
            if(fx_room[i]!=255&&fx_room[i]!=mine){*(float*)(fx+0x3c)=0;muted++;continue;}
            if(!fx_has[i]||fx_src[i].v<=0.f)continue;
            const Src &s=fx_src[i];const float dx=s.x-lx,dy=s.y-ly,d=dx*dx+dy*dy,own=1.f-d/(d+s.k);
            const float by=std::min(own/s.v,4.f);*(float*)(fx+0x3c)*=by;fx_has[i]=false;turned++;turned_by+=by;
        }
    }
    pend_on=false;shake_step();flash_step();
    if(running())rain();
    FN(0x4affe0,void,void)();
}
// while this PC draws: the particles of other rooms are skipped (their id negative: _particles_draw_ex skips those),
// only living ones (a free slot could be taken while drawing), and put back right after
static int hidden_n;static uint16_t hidden_at[ParticleMax];static int hidden_id[ParticleMax];
static void hide_particles(int room){
    hidden_n=0;
    for(int i=0;i<ParticleMax;i++){
        auto p=(uint8_t*)uintptr_t(ParticleArr+i*ParticleSize);const int id=*(int*)p;
        if(id<0)continue;
        const bool theirs=menu_of[i]&&menu_id[i]==id&&menu_of[i]-1!=lsnet::me; // (another player's car menu)
        if(!theirs&&(!*(int*)(p+0xd4)||particle_room[i]==255||particle_room[i]==room))continue;
        if(theirs)menu_hid++;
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
    if((flash_swapped=running())){flash_drawn=*(volatile int*)Flash;*(volatile int*)Flash=flash;}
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
    if(flash_swapped){*(volatile int*)Flash=flash_drawn;flash_swapped=false;}
    show_particles();
    if(!drawn.on)return;drawn.on=false;
    light_set(drawn.light);FN(0x47d2e0,int,int)(drawn.map);*(volatile int*)View=drawn.view;
}
static void reset(){heard=-1;flash=0;me_alive=false;flash_swapped=false;shake=0;shake_at[0]=shake_at[1]=0;actor=nullptr;memset(have_seen,0,sizeof(have_seen));memset(particle_room,255,sizeof(particle_room));memset(menu_of,0,sizeof(menu_of));menu_seat=-1;memset(fx_room,255,sizeof(fx_room));sound_room=255;depth=0;relight=false;}
static bool patch_call(uint32_t site,uint32_t expect,const void *to,const char *what){
    auto p=(uint8_t*)uintptr_t(site);int32_t rel;memcpy(&rel,p+1,4);
    if(p[0]!=0xE8||site+5+rel!=expect){char m[120];snprintf(m,sizeof(m),"lockstep rooms: %s not found",what);log_line(m);return false;}
    DWORD old;if(!VirtualProtect(p,5,PAGE_EXECUTE_READWRITE,&old))return false;
    rel=int32_t(uint32_t(uintptr_t(to))-(site+5));memcpy(p+1,&rel,4);
    VirtualProtect(p,5,old,&old);FlushInstructionCache(GetCurrentProcess(),p,5);return true;
}
static bool patch_jmp(uint32_t fn,const uint8_t *expect,size_t n,const void *to,const char *what){ // a function, all ours
    auto p=(uint8_t*)uintptr_t(fn);
    if(memcmp(p,expect,n)){char m[120];snprintf(m,sizeof(m),"lockstep rooms: %s not found",what);log_line(m);return false;}
    DWORD old;if(!VirtualProtect(p,5,PAGE_EXECUTE_READWRITE,&old))return false;
    p[0]=0xE9;const int32_t rel=int32_t(uint32_t(uintptr_t(to))-(fn+5));memcpy(p+1,&rel,4);
    VirtualProtect(p,5,old,&old);FlushInstructionCache(GetCurrentProcess(),p,5);return true;
}
static void install(){
    static bool done;if(done)return;done=true;
    memset(particle_room,255,sizeof(particle_room));memset(fx_room,255,sizeof(fx_room));
    bool ok=patch_call(0x454c44,0x4548f0,(const void*)&switch_map,"the door's room switch"); // _game_follow_link
    ok&=patch_call(0x41f5b4,0x41efc0,(const void*)&particle_new,"particle (flash)");
    ok&=patch_call(0x41f8c0,0x41efc0,(const void*)&particle_new,"particle (sprite)");
    ok&=patch_call(0x49833a,0x44f810,(const void*)&xymsg_text,"menu lines");
    ok&=patch_call(0x4090cd,0x408e10,(const void*)&new_effect,"sound slot");
    ok&=patch_call(0x40911b,0x408e10,(const void*)&new_effect,"sound slot (2)");
    ok&=patch_call(0x4577d2,0x4affe0,(const void*)&post_sounds,"sound post"); // _update (walking)
    ok&=patch_call(0x457649,0x47db90,(const void*)&reset_lights,"light reset"); // _update (walking)
    static const uint8_t tv[]={0x53,0x83,0xec,0x28,0x8b,0x5c,0x24,0x30},pv[]={0x56,0x53,0x83,0xec,0x24,0x8b,0x74,0x24,0x30};
    ok&=patch_jmp(0x44fb00,tv,sizeof(tv),(const void*)&thing_vol,"_thing_vol");
    ok&=patch_jmp(0x44fb70,pv,sizeof(pv),(const void*)&pos_vol,"_pos_vol");
    static const uint8_t rv[]={0xd9,0x44,0x24,0x08,0xd9,0x1d,0x60,0x03,0xa1,0x00};
    ok&=patch_jmp(0x477870,rv,sizeof(rv),(const void*)&rumble,"_main_rumble_camera");
    if(pdraw)lockstep::render_hook=pdraw_hook;
    log_line(!ok?"lockstep rooms: partly in":off?"lockstep rooms: in (off: DRTC_LS_ONE_ROOM)":"lockstep rooms: in");
}
}
static bool ls_rooms_draw(const uint8_t *t){return t&&lsrooms::running()&&t[4]<200;}
static void ls_rooms_shake(float &x,float &y){x+=lsrooms::shake_at[0];y+=lsrooms::shake_at[1];}
static bool ls_rooms_dead(const uint8_t *t){return t&&FN(0x45d0f0,int,const uint8_t*)(t);} // (_human_is_dead)
static void ls_rooms_draw_begin(const uint8_t *mine){lsrooms::draw_begin(mine);}
static void ls_rooms_draw_end(){lsrooms::draw_end();}
static void ls_rooms_install(){lsrooms::install();}
static void ls_rooms_reset(){lsrooms::reset();}
