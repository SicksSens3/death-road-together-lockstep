// Lockstep over the network (included by online.cpp, after poll_messages). Every PC runs the whole game; each sends
// only its own controller. Messages ride the existing authenticated Steam connection, marked "LS" (handled before the
// main mod's packet decoder): guests send to the host, the host relays to everyone. Each copy waits at the end of a
// frame until it has every player's pad for the next one (input delay Delay frames), so all copies step together.
static void eval_local(const char *word); // online.cpp
static void ls_vote_step(uint32_t f,lockstep::Pad *in,int players); // ls_vote.h
static int ls_menu_pad(lockstep::Pad &mine,uint32_t f); // ls_menu.h: the private pause menu (1: leave the run)
static void (*ls_overlay)(); // ls_menu.h: drawn at the end of the game's own render pass while set
namespace lsnet {
constexpr uint32_t Delay=3;
enum Op:uint8_t{Input=1,SaveChunk=2,Go=3,Hash=4,Leave=5};
struct Slot{lockstep::Pad pad[4];uint8_t have=0;uint32_t frame=0;};
static Slot ring[256];
static bool active,armed_start;static int me=-1,players=0;
static uint8_t save_buf[2][262144];static uint32_t save_len[2];
static uint64_t host_hash[64];static uint32_t host_hash_frame[64];static uint64_t guest_hash[4][64];static uint32_t guest_hash_frame[4][64];
static lockstep::Bot bot;static bool use_bot;
static unsigned matched,mismatched;
constexpr int SharedSlot=7; // guests keep the shared run in a slot their menus never show (slots 0-2 are theirs)
static int load_slot;static bool start_new; // start_new: GO starts a new run (else: load the run save that came with it)
static bool over,on_game_over; // over: the shared run ended (every copy leaves the game-over screen on the same frame)
// a player who leaves sends Leave for the frame its next input was due; every copy has it before it needs that frame,
// so from there on every copy stops waiting for them and frees their survivor at the same frame
static uint32_t left_at[4];static bool quit_to_title;
static bool gone(int k,uint32_t f){return left_at[k]&&f>=left_at[k];}

static Slot &slot(uint32_t f){Slot &s=ring[f&255];if(s.frame!=f){s=Slot{};s.frame=f;}return s;}
static void send_raw(Peer &p,const uint8_t *data,size_t n){
    if(!p.connection)return;
    sockets->SendMessageToConnection(p.connection,data,uint32_t(n),k_nSteamNetworkingSend_ReliableNoNagle,nullptr);
}
static void send_to_guests(const uint8_t *data,size_t n,int except=-1){for(int i=0;i<3;i++)if(i!=except&&peers[i].connection)send_raw(peers[i],data,n);}
static size_t pack_input(uint8_t *b,uint32_t f,int k,const lockstep::Pad &p){
    b[0]='L';b[1]='S';b[2]=Input;memcpy(b+3,&f,4);b[7]=uint8_t(k);memcpy(b+8,p.axes,12);memcpy(b+20,&p.buttons,4);return 24;
}
static void store(uint32_t f,int k,const lockstep::Pad &p){Slot &s=slot(f);s.pad[k]=p;s.have|=uint8_t(1u<<k);}
static void compare(int k,uint32_t f){ // host: player k's hash for frame f against ours, once both are in
    unsigned i=(f/60)&63;
    if(host_hash_frame[i]!=f||guest_hash_frame[k][i]!=f)return;
    guest_hash_frame[k][i]=UINT32_MAX;
    bool same=host_hash[i]==guest_hash[k][i];same?++matched:++mismatched;
    if(!same||f%600==0){char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u player %d %s (%u matched, %u split so far)",f,k+1,same?"in sync":"SPLIT",matched,mismatched);log_line(t);}
}
// a message with the LS mark: from = the peer it came on (host: peers[i] is seat i+1; guest: peers[0] is the host)
static void receive(int from,const uint8_t *b,size_t n){
    if(n<3)return;
    switch(b[2]){
    case Input:{
        if(n!=24||!active)return;
        uint32_t f;memcpy(&f,b+3,4);int k=b[7];if(k>=4)return;
        if(hosting&&k!=from+1)return; // a guest speaks only for its own seat
        lockstep::Pad p;memcpy(p.axes,b+8,12);memcpy(&p.buttons,b+20,4);store(f,k,p);
        if(hosting)send_to_guests(b,n,from);
        break;}
    case SaveChunk:{
        if(hosting||n<12)return;
        uint8_t file=b[3];uint32_t off,total;memcpy(&off,b+4,4);memcpy(&total,b+8,4);
        if(file>1||total>sizeof(save_buf[0])||off+(n-12)>total)return;
        memcpy(save_buf[file]+off,b+12,n-12);save_len[file]=total;break;}
    case Go:{
        if(hosting||n!=8)return;
        players=b[3];for(int i=0;i<4;i++)if(seats[i].id==self_id)me=i;load_slot=SharedSlot;
        start_new=b[4]==1;
        char t[120];snprintf(t,sizeof(t),"lockstep net: GO from the host (%s): %d players, I'm player %d",start_new?"new run":"saved run",players,me+1);log_line(t);
        if(start_new){armed_start=true;break;}
        for(int file=0;file<2;file++){
            char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\%d.%s",save_dir,SharedSlot,file?"slot":"save");
            if(FILE *f=fopen(path,"wb")){fwrite(save_buf[file],1,save_len[file],f);fclose(f);}
        }
        armed_start=true;break;}
    case Leave:{
        if(n!=8||!active||over)return;
        uint32_t f;memcpy(&f,b+3,4);int k=b[7];if(k>=4||left_at[k])return;
        if(hosting&&k!=from+1)return;
        if(hosting)send_to_guests(b,n,from);
        char t[120];snprintf(t,sizeof(t),"lockstep net: player %d leaves the run at frame %u",k+1,f);log_line(t);
        if(k==0){ // the host left: nobody relays the pads any more, so the shared run ends here
            over=true;quit_to_title=true;log_line("lockstep net: the host left; shared session ended");
        }else left_at[k]=f;
        break;}
    case Hash:{
        if(!hosting||n!=15||from<0||from>2)return;
        uint32_t f;uint64_t h;memcpy(&f,b+3,4);memcpy(&h,b+7,8);
        unsigned i=(f/60)&63;guest_hash[from+1][i]=h;guest_hash_frame[from+1][i]=f;
        compare(from+1,f);
        break;}
    }
}
static void pump(){
    p_SteamAPI_RunCallbacks();sockets->RunCallbacks();
    uint64_t now=GetTickCount64();for(auto &p:peers)poll_messages(p,now);
}
// end of frame f (inside SwapWindow): send our pad for f+1+Delay, wait for everyone's pads for f+1, apply them
static void frame_end(uint32_t f){
    lockstep::Pad mine=use_bot?bot.step():lockstep::local_pad(true);
    if(over){ // after the run: everyone is in their own menus, so nothing more to share or compare
        lockstep::set_pad(0,mine,lockstep::virtual_ms());for(int k=1;k<4;k++)lockstep::set_pad(k,lockstep::Pad{},lockstep::virtual_ms());
        return;
    }
    if(ls_menu_pad(mine,f)){ // leave the run: tell everyone which frame we stop at, then go back to our own title
        uint32_t at=f+1+Delay;uint8_t m[8]={'L','S',Leave};memcpy(m+3,&at,4);m[7]=uint8_t(me);
        if(hosting)send_to_guests(m,8);else send_raw(peers[0],m,8);
        over=true;quit_to_title=true;
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: I left the run (from frame %u)",f,at);log_line(t);
        return;
    }
    uint8_t b[24];size_t n=pack_input(b,f+1+Delay,me,mine);store(f+1+Delay,me,mine);
    if(hosting)send_to_guests(b,n);else send_raw(peers[0],b,n);
    uint8_t want=0;for(int k=0;k<players;k++)if(!gone(k,f+1))want|=uint8_t(1u<<k);
    uint64_t start=GetTickCount64(),told=start;
    while((slot(f+1).have&want)!=want){
        pump();
        if((slot(f+1).have&want)==want)break;
        uint64_t now=GetTickCount64();
        if(now-told>2000){told=now;char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u waiting for players (have %x of %x)",f+1,slot(f+1).have,want);log_line(t);}
        if(now-start>30000){log_line("lockstep net: no input for 30 s; going on with neutral pads");break;}
        if(over)return; // the host left while we waited
        Sleep(0);
    }
    lockstep::Pad in[4];for(int k=0;k<4;k++)in[k]=k<players&&!gone(k,f+1)?slot(f+1).pad[k]:lockstep::Pad{};
    for(int k=1;k<players;k++)if(left_at[k]==f+1){ // their survivor goes back to the team (_try_unjoin, eax = player)
        uint32_t a=uint32_t(k),fn=0x42d5f0;__asm__ volatile("call *%1":"+a"(a):"r"(fn):"ecx","edx","memory","cc");
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: player %d is gone; their survivor rejoins the team (%s)",f+1,k+1,a?"ok":"kept");log_line(t);
    }
    ls_vote_step(f+1,in,players); // shared choice screens: everyone votes (the menu gets neutral pads meanwhile)
    for(int k=0;k<4;k++)lockstep::set_pad(k,in[k],lockstep::virtual_ms());
    // the run ends when the game-over screen closes: from there each player is back in their own title menus (save
    // slots, profiles), which aren't shared, so the session stops here, on the same frame on every copy
    if(((int(__cdecl*)())uintptr_t(0x4069e0))()==0x4d13f0)on_game_over=true; // _state_current: _game_over_state
    else if(on_game_over){
        over=true;char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u: the run is over; shared session ended (%u checks matched, %u split)",f,matched,mismatched);log_line(t);
        return;
    }
    if(f%60==0){
        uint32_t rng;unsigned live;uint64_t h=lockstep::state_hash(&rng,&live);
        if(hosting){unsigned i=(f/60)&63;host_hash[i]=h;host_hash_frame[i]=f;for(int k=1;k<players;k++)compare(k,f);}
        else{uint8_t m[15]={'L','S',Hash};memcpy(m+3,&f,4);memcpy(m+7,&h,8);send_raw(peers[0],m,15);}
        if(f%600==0){char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u hash %016llx things %u",f,(unsigned long long)h,live);log_line(t);}
    }
}
static void begin(){ // at the sync, every copy
    active=true;
    for(uint32_t f=1;f<=Delay+1;f++)for(int k=0;k<players;k++)store(f,k,lockstep::Pad{});
    use_bot=getenv("DRTC_LS_BOT")!=nullptr;
    bot.rng=0x9E3779B97F4A7C15ull*uint64_t(me+3)|1;
    char t[120];snprintf(t,sizeof(t),"lockstep net: started: player %d of %d%s",me+1,players,use_bot?" (bot)":"");log_line(t);
}
// host: send the run save and GO to everyone connected, then load it here too
static bool host_start(const char *folder,int slot){
    int connected=0;for(int i=0;i<3;i++)if(peers[i].connection&&seats[i+1].id)connected++;
    players=1+connected;me=0;load_slot=slot;
    for(int file=0;file<2;file++){
        char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\%d.%s",folder,slot,file?"slot":"save");
        FILE *f=fopen(path,"rb");if(!f){log_line("lockstep net: no run save to send");return false;}
        save_len[file]=uint32_t(fread(save_buf[file],1,sizeof(save_buf[file]),f));fclose(f);
        if(strcmp(folder,save_dir)){char to[MAX_PATH];snprintf(to,sizeof(to),"%s\\%d.%s",save_dir,slot,file?"slot":"save");CopyFileA(path,to,FALSE);}
        for(uint32_t off=0;off<save_len[file];off+=1000){
            uint32_t len=std::min<uint32_t>(1000,save_len[file]-off);uint8_t m[1012]={'L','S',SaveChunk,uint8_t(file)};
            memcpy(m+4,&off,4);memcpy(m+8,&save_len[file],4);memcpy(m+12,save_buf[file]+off,len);send_to_guests(m,12+len);
        }
    }
    uint8_t go[8]={'L','S',Go,uint8_t(players),0,0,0,0};send_to_guests(go,8);
    char t[120];snprintf(t,sizeof(t),"lockstep net: host sent the run (%u+%u bytes) and GO to %d guests",save_len[0],save_len[1],connected);log_line(t);
    armed_start=true;start_new=false;return true;
}
// host, at START with guests in the lobby: every copy starts the new run together from its title screen, in the
// shared slot, with the lobby's characters (the seats, sent to the guests before this). Nothing is made on the host
// alone first: a run made on one copy leaves state the others don't have (the run seed, the session, the screens).
static void host_start_new(){
    int connected=0;for(int i=0;i<3;i++)if(peers[i].connection&&seats[i+1].id)connected++;
    players=1+connected;me=0;load_slot=SharedSlot;
    uint8_t go[8]={'L','S',Go,uint8_t(players),1,0,0,0};send_to_guests(go,8);
    char t[120];snprintf(t,sizeof(t),"lockstep net: host sent GO (new run) to %d guests",connected);log_line(t);
    armed_start=true;start_new=true;
}
}
// Seats (from sicks/seats): player k = controller k on every copy, and a player with no character takes the first
// free teammate. Runs at each frame end on every copy, after the pads, so it is part of the simulation.
namespace lsnet {
inline uint32_t rd(uint32_t a){return *(volatile uint32_t*)uintptr_t(a);}
static uint32_t seat_slot(int k){return rd(0x9e20e8+4*k);}
static void seats_frame(uint32_t f){
    if(rd(0xa103a4)!=0||[]{for(int k=0;k<4;k++)if(rd(0xa10570+k*0x1b4)!=uint32_t(k))return true;return false;}()){
        *(volatile uint32_t*)uintptr_t(0xa103a4)=0;((void(__cdecl*)())uintptr_t(0x47d1e0))(); // _main_update_joy_base
    }
    auto team_count=(int(__cdecl*)(int,int))uintptr_t(0x4b4830);auto team_at=(int(__cdecl*)(int,int))uintptr_t(0x4b48d0);
    if(team_count(1,1)<=0)return;
    for(int k=1;k<players&&k<4;k++){
        if(seat_slot(k)||left_at[k])continue;
        auto owned=[&](int c){for(int j=0;j<4;j++){uint32_t t=seat_slot(j);if(t&&int(rd(t+0x148))==c)return true;}return false;};
        int c=-1;for(int i=0;i<4;i++){int x=team_at(i,1);if(x>0&&!owned(x)){c=x;break;}}
        if(c<0)continue;
        uint32_t a=uint32_t(k),d=0,cc=uint32_t(c),fn=0x45d1f0; // _cycle_set_buddy(eax player, edx 0, ecx character)
        __asm__ volatile("call *%3":"+a"(a),"+d"(d),"+c"(cc):"r"(fn):"memory","cc");
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: player %d takes character %d (%s)",f,k+1,c,seat_slot(k)?"ok":"failed");log_line(t);
    }
}
static void frame_hook(uint32_t f){frame_end(f);if(!over)seats_frame(f);}
}
namespace lsnet{static bool loading;}
// Each tick before lockstep: the host starts it (tests: DRTC_LS_NET_START=ms after the first tick, once
// DRTC_LS_NET_PLAYERS (default 2) are connected; the run save from DRTC_LS_FIXTURE or the profile); every copy loads
// the run when the start arrives, and the sync in the load handler starts the clock and the input stream.
static uint64_t lsnet_watch;
static void ls_net_tick(){
    static const char *at=getenv("DRTC_LS_NET_START");static uint64_t first;static bool sent;
    if(at&&hosting&&lobby_id&&!sent){
        uint64_t now=GetTickCount64();if(!first)first=now;
        int want=getenv("DRTC_LS_NET_PLAYERS")?atoi(getenv("DRTC_LS_NET_PLAYERS")):2,ready=1;
        for(int i=0;i<3;i++)if(peers[i].connection&&peers[i].session.phase==drnet::Phase::Ready&&seats[i+1].id)ready++;
        if(now-first>=strtoull(at,nullptr,10)&&ready>=want){sent=true;const char *fx=getenv("DRTC_LS_FIXTURE");lsnet::host_start(fx?fx:save_dir,0);}
    }
    if(lsnet::quit_to_title){lsnet::quit_to_title=false;eval_local("quit-to-title");log_line("lockstep net: back to the title");}
    if(lsnet::armed_start){
        lsnet::armed_start=false;lsnet::loading=true;
        char slot[24];snprintf(slot,sizeof(slot),"%d saveslot!",lsnet::load_slot);
        ls_sync_armed=true;ls_sync_new=lsnet::start_new;lockstep::init_pin=ls_init_pin;ls_bind_sync();
        ((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)(slot);
        if(lsnet::start_new){
            // what start-the-actual-game-here does (game-select.df: gogo, then MAIN_EVENT_NEW), done directly; the
            // clock starts inside the new-session handler, and start-game1 recruits the seats' characters
            log_line("lockstep net: starting the new run (the clock starts inside the new-session handler)");
            eval_local("MAIN_EVENT_NEW");int ev=((int(__cdecl*)(void*))uintptr_t(0x425560))((void*)0xa3fb20);
            eval_local("mission{ 0 to ZOMBOTOWN }");
            ((void(__cdecl*)())uintptr_t(0x475110))();      // _main_do_gogo
            ((int(__cdecl*)(int))uintptr_t(0x478190))(ev);  // _main_trigger_event(MAIN_EVENT_NEW)
        }else{
            log_line("lockstep net: loading the run (the clock starts inside the load handler)");
            // what "continue the saved game" does (game-select.df: gogo, then MAIN_EVENT_DO_LOAD = 9), done directly:
            // a lobby guest's script VM has no cyoa{ continue-the-saved-game-here }
            ((void(__cdecl*)())uintptr_t(0x475110))();      // _main_do_gogo
            ((int(__cdecl*)(int))uintptr_t(0x478190))(9);   // _main_trigger_event(MAIN_EVENT_DO_LOAD)
        }
        char t[120];snprintf(t,sizeof(t),"lockstep net: load posted (queue %d)",*(volatile int*)0xa1163c);log_line(t);
        lsnet_watch=GetTickCount64();
    }
    if(lsnet_watch&&!lockstep::clock_state.active&&GetTickCount64()-lsnet_watch<6000){
        static uint64_t last;if(GetTickCount64()-last>500){last=GetTickCount64();char t[120];snprintf(t,sizeof(t),"lockstep net: waiting for the load, state %x queue %d pause %d gogo %d",((int(__cdecl*)())uintptr_t(0x4069e0))(),*(volatile int*)0xa1163c,*(volatile int*)0xa11640,*(volatile int*)0x86db1c);log_line(t);}
    }
}
static bool ls_net_loading(){return lsnet::loading;}
static void ls_net_frame_hook(uint32_t f){lsnet::frame_hook(f);ls_net_mode=true;ls_experiment_frame(f);} // (+ the test logs and tools)
static void ls_rings_install(); // ls_menu.h
static void ls_net_begin(){lsnet::loading=false;lsnet::begin();ls_rings_install();}
// Each player's own camera (drawing only). The game's camera (_camera 0xa10340) is part of the simulation (which
// zombies are on screen, spawns, room links), so it stays the shared one; while the room is drawn it is swapped for
// this player's own camera, which follows their survivor, and put back right after. Every human is always in the same
// room, so only the position inside it differs.
namespace lsview {
static float x,y;static bool have;static float saved[9];static bool swapped;
static uint8_t *mine(){
    if(!lsnet::active||lsnet::over||lsnet::me<0||lsnet::me>3)return nullptr;
    auto t=*(uint8_t**)uintptr_t(0x9e20e8+4*lsnet::me);
    return t&&t[4]==*(uint8_t*)0x9d6294?t:nullptr;
}
static void begin(){
    swapped=false;auto t=mine();if(!t){have=false;return;}
    float tx,ty;memcpy(&tx,t+0x2c,4);memcpy(&ty,t+0x30,4);
    if(!have||std::fabs(tx-x)>400||std::fabs(ty-y)>400){x=tx;y=ty;have=true;} // a new room or a respawn: no slide
    else{x+=(tx-x)*.18f;y+=(ty-y)*.18f;}
    memcpy(saved,(void*)0xa10340,sizeof(saved));

    memcpy((void*)0xa10340,&x,4);memcpy((void*)0xa10344,&y,4);swapped=true;
}
static void end(){if(swapped)memcpy((void*)0xa10340,saved,sizeof(saved));swapped=false;}
}
