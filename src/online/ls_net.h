// Lockstep over the network (included by online.cpp, after poll_messages). Every PC runs the whole game; each sends
// only its own controller. Messages ride the existing authenticated Steam connection, marked "LS" (handled before the
// main mod's packet decoder): guests send to the host, the host relays to everyone. Each copy waits at the end of a
// frame until it has every player's pad for the next one (input delay Delay frames), so all copies step together.
static void eval_local(const char *word); // online.cpp
static void ls_vote_step(uint32_t f,lockstep::Pad *in,int players); // ls_vote.h
static int ls_menu_pad(lockstep::Pad &mine,uint32_t f);
static void ls_vote_mouse(lockstep::Pad &mine,bool bot); // ls_menu.h: our pointer on a vote, into our pad // ls_menu.h: the private pause menu (1: leave the run)
static void (*ls_overlay)(); // ls_menu.h: drawn at the end of the game's own render pass while set
static void ls_vote_reset();static void ls_menu_reset(); // ls_vote.h, ls_menu.h: a new run starts clean
static void ls_sync_take(uint32_t f);static void ls_sync_split(int k,uint32_t f); // ls_sync.h: split reports
static void ls_sync_receive(int from,const uint8_t *b,size_t n);static void ls_sync_reset();
static void ls_safe_pads(uint32_t f,lockstep::Pad *in);static void ls_safe_step(uint32_t f);static int ls_safe_kind(int k); // ls_safe.h: exits are safe zones
static void ls_safe_reset();static void ls_safe_install();static int ls_safe_left();static bool ls_safe_link(uint8_t *t,void *tile);static bool ls_safe_player(uint8_t *t);
static int ls_safe_driver();static uint8_t *ls_safe_car();static int ls_safe_out(); // ls_safe.h: who drives the car (-1), the car, who's still out (bits)
static bool ls_rooms_draw(const uint8_t *t);static void ls_rooms_draw_begin(const uint8_t *mine);static void ls_rooms_draw_end(); // ls_rooms.h: separate rooms
static void ls_rooms_install();static void ls_rooms_reset();static bool ls_rooms_dead(const uint8_t *t);static void ls_rooms_shake(float &x,float &y);
static void ls_sync_fix_point(uint32_t f,bool marked);static void ls_sync_mark(lockstep::Pad &pad,uint32_t g);
namespace lsnet {
// Input delay (frames): each player's pads go into the frame `delay` ahead of the one they are pressed in. Each copy
// uses the host's current value for its own pads; pads carry absolute frame numbers, so a change never makes copies
// apply different pads to a frame (growing: the skipped frames repeat the current pad; shrinking: nothing new is sent
// until the frame number catches up). The host sets it from the measured round trips (DRTC_LS_DELAY=n: fixed).
constexpr uint32_t Delay=3,MaxDelay=15,Window=24;
static uint32_t delay=Delay,sent_to,applied;
static uint32_t start_delay; // the delay a run starts with (GO carries it, so every copy starts the same) // sent_to: the last frame our pad is in; applied: the last frame applied
enum Op:uint8_t{Input=1,SaveChunk=2,Go=3,Hash=4,Leave=5,Ping=6,Pong=7,SetDelay=8,ReadyUp=9,LobbyState=10,CustChunk=20,StatsChunk=21,JoinWait=22,Names=23}; // (11-15: ls_sync.h)
// the lobby before a shared run: bit k of ready_mask = seat k is ready (bit 0: the host pressed START); count_left:
// the countdown's seconds on screen (0: none). The host owns both and sends them to everyone (LobbyState).
static uint8_t ready_mask,count_left;static uint64_t count_from;
// the run's game mode: an index into mode_words (gamemodes.df's modes, in its order), -1 not chosen yet. The host
// picks it on the game's own mode screen; it goes out with LobbyState and GO, and every copy sets it before the run.
constexpr int Modes=23;constexpr uintptr_t ModeIndex=0xa3f6b8;static int mode=-1;static bool host_choosing,back_to_title;
static const char *const mode_words[Modes]={"defaultmode","familiarchars","specialchars","shortroad","longroad","4jerksmode",
    "deadlier","familiarcharsEX","specialcharsEX","marathonmode","kepamode","4jerksmodeEX","endlessmode","OPPmode",
    "quicknightmare","theinfection","weathermode","thelongsiege","sceptermode","mutationmode","theinfectionEX",
    "mutationmodeEX","horrormode"};
static const char *const mode_titles[Modes]={"NORMAL","FAMILIAR CHARACTERS","RARE CHARACTERS","SHORT TRIP TO HECK",
    "LONG WINDING ROAD","FOUR JERKS","DEADLIER ROAD","FAMILIAR EXTREME","RARE EXTREME","MARATHON","K*E*P*A",
    "FOUR JERKS EXTREME","ENDLESS","O*P*P","QUICK DEATH","INFECTION","SEVERE WEATHER","RPG","FOUR JERKS SCEPTER",
    "MUTATION","INFECTION EXTREME","MUTATION EXTREME","THE HORRORS"};
static int vm_pop(){return ((int(__cdecl*)(void*))uintptr_t(0x425560))((void*)0xa3fb20);}
// a script value read from here: the script hands it to party action 61 (party_game.h), which keeps it
static int took;
static int vm_value(const char *expr){took=0;char c[160];snprintf(c,sizeof(c),"%s 61 dr-party-action drop",expr);eval_local(c);return took;}
static int mode_index(const char *word){for(int i=0;i<Modes;i++)if(!strcmp(word,mode_words[i]))return i;return -1;}
static int read_mode(){ // the mode this copy's game has chosen (its gamemode_applyword), as an index; -1 unknown
    // (a word popped from here reads as 1, so the script compares: v= as gamemode? does)
    // (a word popped from here reads as 1: the script compares, with a helper that turns v= into 1 or 0)
    if(!((void*(__cdecl*)(void*,const char*))uintptr_t(0x4252c0))((void*)0xa3fb20,"dr-ls-same"))eval_local(": dr-ls-same v= if 1 else 0 then ;");
    for(int i=0;i<Modes;i++){char c[96];snprintf(c,sizeof(c),"gamemode_applyword gamedef{ ' %s } dr-ls-same",mode_words[i]);if(vm_value(c)==1)return i;}
    return -1;
}
static void apply_mode(int i){
    // gamemode_applyword is native: the applyword of the mode at index *(int*)0xa3f6b8 (the mode screen's pick, in
    // gamemodes.df's order); setting that index sets the mode
    if(i<0||i>=Modes)i=0;*(volatile int*)uintptr_t(ModeIndex)=i;
    char t[120];snprintf(t,sizeof(t),"lockstep net: game mode %s (%s), check %d",mode_titles[i],mode_words[i],read_mode());log_line(t);
}
struct Slot{lockstep::Pad pad[4];uint8_t have=0;uint32_t frame=0;};
static Slot ring[256];
static bool active,armed_start;static int me=-1,players=0;
// the seats with a player in this run (bit k: seat k). A seat below the last player's without one (a bot's, or one
// whose player left the lobby) is gone from the first frame on every copy: nobody's pads are waited for there.
static uint8_t human_mask=1;
static int seat_char[4]; // the character made for each seat at the start (party_game.h, every copy the same)
static void count_players(){ // host, at the start: the seats with a connected player
    human_mask=1;for(int i=0;i<3;i++)if(peers[i].connection&&seats[i+1].id)human_mask|=uint8_t(2u<<i);
    players=1;for(int k=1;k<4;k++)if(human_mask&(1u<<k))players=k+1;
}
static uint8_t save_buf[2][262144];static uint32_t save_len[2];
// The run's custom characters. At the start of a run the game shuffles the saved custom characters into the pool of
// familiar people met on the road (game-start.df: savechar#-list shuffles to familiar-stack), and the road events
// recruit from that pool: a copy with other custom characters drew other numbers from the first frame on. The host
// sends its custchars.save before GO; every copy (the host too) loads that list into its game's memory for the run
// (the custom character table is put back byte for byte afterwards; nothing is written to anyone's custchars.save).
static uint8_t cust_buf[131072];static uint32_t cust_len;static bool cust_have;
// The run's unlocks (gstats.save: the unlocked perks, traits and modes, the win and kill counts). The game reads them
// on the road (the perks and traits it rolls for the people it makes), so a copy with other unlocks drew other
// numbers. The host sends its gstats.save before GO. A guest keeps its own file aside (dr-own-gstats.save) and puts
// the host's in its place for the run: the game rebuilds its script VM at the start of a run and reads gstats.save
// again then, before any of this mod's script words exist, so the file itself has to be the host's. When the run is
// over, the guest's own file comes back with what went up during the run added (see merge_stat); a copy that
// crashed mid-run puts its own file back at its next start.
static char stats_buf[65536];static uint32_t stats_len;static bool stats_have;
static uint64_t host_hash[64];static uint32_t host_hash_frame[64];static uint64_t guest_hash[4][64];static uint32_t guest_hash_frame[4][64];
static lockstep::Bot bot;static bool use_bot;
static unsigned matched,mismatched;
constexpr int SharedSlot=7; // guests keep the shared run in a slot their menus never show (slots 0-2 are theirs)
static int load_slot;static bool start_new; // start_new: GO starts a new run (else: load the run save that came with it)
static bool over,on_game_over; // over: the shared run ended (every copy leaves the game-over screen on the same frame)
// a player who leaves sends Leave for the frame its next input was due; every copy has it before it needs that frame,
// so from there on every copy stops waiting for them and frees their survivor at the same frame
static uint32_t left_at[4];static bool quit_to_title;
// a line at the top of everyone's screen for a few seconds (ls_menu.h lsspectate::draw): who left the run
static char toast[96];static uint64_t toast_until;
static void say(int k,bool lost){snprintf(toast,sizeof(toast),lost?"PLAYER %d LOST CONNECTION - THEIR SURVIVOR STAYS WITH THE TEAM":"PLAYER %d LEFT - THEIR SURVIVOR STAYS WITH THE TEAM",k+1);toast_until=GetTickCount64()+6000;}
static const char *left_note; // why this copy's run ended, for its title screen (null: it ended normally)
static bool gone(int k,uint32_t f){return left_at[k]&&f>=left_at[k];}
// Joining a run that's on, or coming back after a drop: that player waits at their title (sending JoinWait). The game
// saves the run only on the road, between stops; at the next such save every copy stops on that same frame (the save
// happens in the shared simulation, and the host's Regroup bit is on its pad for that frame), and everyone, the new
// player too, loads the host's save of it, as at the start of a saved run. Each player gets their survivor back
// (want_name, sent by the host before GO); a new player takes a free teammate, or watches until one joins the team.
constexpr uint32_t Regroup=1u<<22; // on the host's pad: someone is waiting to join (never a game button)
static bool regrouping,saved_now,host_in_run,regroup_seen;static uint64_t regroup_from,wait_seen[4];
static char want_name[4][40]; // after a regroup: the survivor each seat takes ("" none)
// after a regroup: the seats new to the run (bit k). One whose player finds no free teammate gets their own lobby
// character recruited into the team (if it has room), on frame 2 on every copy, the way a new run recruits them
static uint8_t newcomers;static bool recruiting;
constexpr size_t NamesBytes=3+sizeof(want_name)+1+3*sizeof(drnet::Character);
static uint64_t run_id[4]; // host: the Steam id in each seat this run
// the options' Fast Text (_settings+0x18, per PC) sets how fast an event's text types out (10 letters a frame or 1):
// a PC whose text was still typing took the same A press as "finish the text" where another took it as "next page".
// A shared run uses the host's (GO carries it; lsinput swaps it in at the sync and gives each PC its own back).
// run_fast_text and own_fast_text(): ls_input.h (included first)
static struct Played{uint64_t id;char name[40];}played[8]; // host: who played which survivor (by name), this lobby
static void notice(const char *s){snprintf(toast,sizeof(toast),"%s",s);toast_until=GetTickCount64()+6000;}

static Slot &slot(uint32_t f){Slot &s=ring[f&255];if(s.frame!=f){s=Slot{};s.frame=f;}return s;}
static void send_raw(Peer &p,const uint8_t *data,size_t n,bool reliable=true){
    // only to a peer past the handshake: before that its copy decodes everything as the main mod's packets, and an
    // "LS" message there is invalid (it drops the connection)
    if(!p.connection||p.session.phase!=drnet::Phase::Ready)return;
    sockets->SendMessageToConnection(p.connection,data,uint32_t(n),reliable?k_nSteamNetworkingSend_ReliableNoNagle:k_nSteamNetworkingSend_UnreliableNoNagle,nullptr);
}
static void send_to_guests(const uint8_t *data,size_t n,int except=-1,bool reliable=true){for(int i=0;i<3;i++)if(i!=except&&peers[i].connection)send_raw(peers[i],data,n,reliable);}
static void send_customs(){ // host, before GO
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\custchars.save",save_dir);
    cust_len=0;if(FILE *f=fopen(path,"rb")){cust_len=uint32_t(fread(cust_buf,1,sizeof(cust_buf),f));if(fgetc(f)!=EOF)cust_len=0;fclose(f);}
    cust_have=true;
    uint32_t off=0;do{
        uint32_t len=std::min<uint32_t>(1000,cust_len-off);uint8_t m[1012]={'L','S',CustChunk,0};
        memcpy(m+4,&off,4);memcpy(m+8,&cust_len,4);memcpy(m+12,cust_buf+off,len);send_to_guests(m,12+len);off+=len;
    }while(off<cust_len);
    char t[96];snprintf(t,sizeof(t),"lockstep net: sent the run's custom characters (%u bytes)",cust_len);log_line(t);
}
static void send_stats(){ // host, before GO
    eval_local("gstats{ save }"); // (the file as it is in the host's memory now)
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\gstats.save",save_dir);
    stats_len=0;if(FILE *f=fopen(path,"rb")){stats_len=uint32_t(fread(stats_buf,1,sizeof(stats_buf),f));if(fgetc(f)!=EOF)stats_len=0;fclose(f);}
    stats_have=true;
    uint32_t off=0;do{
        uint32_t len=std::min<uint32_t>(1000,stats_len-off);uint8_t m[1012]={'L','S',StatsChunk,0};
        memcpy(m+4,&off,4);memcpy(m+8,&stats_len,4);memcpy(m+12,stats_buf+off,len);send_to_guests(m,12+len);off+=len;
    }while(off<stats_len);
    char t[96];snprintf(t,sizeof(t),"lockstep net: sent the run's unlocks (%u bytes)",stats_len);log_line(t);
}
static void send_up(const uint8_t *data,size_t n,bool reliable=true){if(hosting)send_to_guests(data,n,-1,reliable);else send_raw(peers[0],data,n,reliable);}
// Our pads for the last Window frames up to sent_to, in one unreliable message ('L','S',Input,player,first frame,
// count, then 16 bytes a pad). Every frame sends the window again, so a lost message costs nothing; while a copy waits
// it repeats it, so a longer loss is filled too.
static void store(uint32_t f,int k,const lockstep::Pad &p){Slot &s=slot(f);s.pad[k]=p;s.have|=uint8_t(1u<<k);}
static void send_window(bool reliable=false){
    if(!sent_to)return;
    uint32_t first=sent_to>=Window?sent_to-Window+1:1,count=sent_to-first+1;
    uint8_t b[9+Window*16]={'L','S',Input,uint8_t(me)};memcpy(b+4,&first,4);b[8]=uint8_t(count);
    for(uint32_t i=0;i<count;i++){const auto &p=slot(first+i).pad[me];memcpy(b+9+i*16,p.axes,12);memcpy(b+9+i*16+12,&p.buttons,4);}
    send_up(b,9+count*16,reliable);
}
static double now_ms(){LARGE_INTEGER c,fq;QueryPerformanceCounter(&c);QueryPerformanceFrequency(&fq);return double(c.QuadPart)*1000.0/double(fq.QuadPart);}
static double rtt[4]; // host: each guest's round trip (ms, smoothed)
// host: each guest's last 24 round trips (6 s): the delay follows the second worst, so a connection that jumps
// around gets the frames it needs (fewer waits), while one freak spike doesn't add delay
constexpr int Samples=24;static double rtt_seen[4][Samples];static int rtt_count[4];
static double rough_rtt(int k){
    int n=std::min(rtt_count[k],Samples);if(!n)return rtt[k];
    double a=0,b=0;for(int i=0;i<n;i++){double r=rtt_seen[k][i];if(r>a){b=a;a=r;}else if(r>b)b=r;}
    return n>1?b:a;
}
static void compare(int k,uint32_t f){ // host: player k's hash for frame f against ours, once both are in (every frame)
    unsigned i=f&63;
    if(host_hash_frame[i]!=f||guest_hash_frame[k][i]!=f)return;
    guest_hash_frame[k][i]=UINT32_MAX;
    bool same=host_hash[i]==guest_hash[k][i];same?++matched:++mismatched;
    if(!same)ls_sync_split(k,f);
    if((!same&&mismatched<=3)||f%600==0){char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u player %d %s (%u matched, %u split so far)",f,k+1,same?"in sync":"SPLIT",matched,mismatched);log_line(t);}
}
// a message with the LS mark: from = the peer it came on (host: peers[i] is seat i+1; guest: peers[0] is the host)
static void receive(int from,const uint8_t *b,size_t n){
    if(n<3)return;
    switch(b[2]){
    case Input:{
        if(n<9||!active)return;
        int k=b[3];uint32_t first;memcpy(&first,b+4,4);uint32_t count=b[8];
        if(k>=4||count>Window||n!=9+count*16)return;
        if(hosting&&k!=from+1)return; // a guest speaks only for its own seat
        if(hosting&&left_at[k])return; // (gone: the host sent everyone their last pads with the Leave)
        for(uint32_t i=0;i<count;i++){
            uint32_t f=first+i;if(f<=applied||f>applied+200||(left_at[k]&&f>=left_at[k]))continue; // (only frames still to come, inside the ring)
            Slot &s=slot(f);if(s.have&(1u<<k))continue;
            lockstep::Pad p;memcpy(p.axes,b+9+i*16,12);memcpy(&p.buttons,b+9+i*16+12,4);store(f,k,p);
        }
        if(hosting)send_to_guests(b,n,from,false);
        break;}
    case Ping:{ // host -> guest: echo it
        if(hosting||n!=11)return;
        uint8_t m[11];memcpy(m,b,11);m[2]=Pong;send_raw(peers[0],m,11,false);break;}
    case Pong:{
        if(!hosting||n!=11||from<0||from>2)return;
        double sent;memcpy(&sent,b+3,8);double r=now_ms()-sent;if(r<0||r>5000)return;
        rtt[from+1]=rtt[from+1]?rtt[from+1]*.8+r*.2:r;rtt_seen[from+1][rtt_count[from+1]++%Samples]=r;break;}
    case SetDelay:{
        if(hosting||n!=4||b[3]<1||b[3]>MaxDelay)return;
        if(delay!=b[3]){char t[96];snprintf(t,sizeof(t),"lockstep net: input delay %u -> %u frames (from the host)",delay,b[3]);log_line(t);}
        delay=b[3];break;}
    case SaveChunk:{
        if(hosting||n<12)return;
        uint8_t file=b[3];uint32_t off,total;memcpy(&off,b+4,4);memcpy(&total,b+8,4);
        if(file>1||total>sizeof(save_buf[0])||off+(n-12)>total)return;
        memcpy(save_buf[file]+off,b+12,n-12);save_len[file]=total;break;}
    case CustChunk:{
        if(hosting||n<12)return;
        uint32_t off,total;memcpy(&off,b+4,4);memcpy(&total,b+8,4);
        if(total>sizeof(cust_buf)||off+(n-12)>total)return;
        if(off==0)cust_have=false;
        memcpy(cust_buf+off,b+12,n-12);cust_len=total;if(off+(n-12)==total)cust_have=true;break;}
    case StatsChunk:{
        if(hosting||n<12)return;
        uint32_t off,total;memcpy(&off,b+4,4);memcpy(&total,b+8,4);
        if(total>sizeof(stats_buf)||off+(n-12)>total)return;
        if(off==0)stats_have=false;
        memcpy(stats_buf+off,b+12,n-12);stats_len=total;if(off+(n-12)==total)stats_have=true;break;}
    case Go:{
        if(hosting||n!=9)return;
        run_fast_text=b[8]!=0;
        players=b[3];human_mask=b[7]?b[7]:uint8_t((1u<<players)-1);for(int i=0;i<4;i++)if(seats[i].id==self_id)me=i;load_slot=SharedSlot;
        start_new=b[4]==1;mode=b[5]<Modes?int(b[5]):0;start_delay=b[6]>=1&&b[6]<=MaxDelay?b[6]:Delay;
        char t[120];snprintf(t,sizeof(t),"lockstep net: GO from the host (%s): %d players, I'm player %d",start_new?"new run":"saved run",players,me+1);log_line(t);
        host_in_run=false;
        if(start_new){memset(want_name,0,sizeof(want_name));newcomers=0;armed_start=true;break;}
        for(int file=0;file<2;file++){
            char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\%d.%s",save_dir,SharedSlot,file?"slot":"save");
            if(FILE *f=fopen(path,"wb")){fwrite(save_buf[file],1,save_len[file],f);fclose(f);}
        }
        armed_start=true;break;}
    case Leave:{ // (b[8], if there: 1 = their connection was lost, else they left)
        if((n!=8&&n!=9)||!active||over)return;
        uint32_t f;memcpy(&f,b+3,4);int k=b[7];if(k>=4||left_at[k])return;
        if(hosting&&k!=from+1)return;
        if(hosting)send_to_guests(b,n,from);
        char t[120];snprintf(t,sizeof(t),"lockstep net: player %d leaves the run at frame %u",k+1,f);log_line(t);
        if(k==0){ // the host left: nobody relays the pads any more, so the shared run ends here
            over=true;quit_to_title=true;left_note="THE HOST LEFT: THE RUN ENDED";log_line("lockstep net: the host left; shared session ended");
        }else if(k==me&&!hosting){ // the host stopped hearing from us and went on without us
            over=true;quit_to_title=true;left_note="YOUR CONNECTION DROPPED - THE OTHERS WENT ON: YOU REJOIN AT THEIR NEXT STOP";log_line("lockstep net: the host dropped this copy from the run");
        }else{left_at[k]=f;say(k,n==9&&b[8]==1);}
        break;}
    case ReadyUp:{ // guest -> host: READY UP pressed (b[3]: 1 ready, 0 not)
        if(!hosting||n!=4||from<0||from>2||active)return;
        uint8_t bit=uint8_t(2u<<from);if(b[3])ready_mask|=bit;else ready_mask&=uint8_t(~bit);break;}
    case LobbyState:{
        if(hosting||n!=7||active||b[4]>5)return;
        ready_mask=b[3];count_left=b[4];mode=b[5]<Modes?int(b[5]):-1;host_choosing=b[6]&1;host_in_run=(b[6]&2)!=0;break;}
    case JoinWait:{ // guest -> host: at the title, free to load a run (someone late, or back after a drop or a regroup)
        if(!hosting||n!=3||from<0||from>2)return;
        wait_seen[from+1]=GetTickCount64();break;}
    case Names:{ // host -> guests, before GO after a regroup: the survivor each seat takes
        if(hosting||n!=NamesBytes)return;
        memcpy(want_name,b+3,sizeof(want_name));for(auto &w:want_name)w[39]=0;
        newcomers=b[3+sizeof(want_name)]&0x0e;
        for(int k=1;k<4;k++)if(newcomers&(1u<<k)){drnet::Character c;memcpy(&c,b+4+sizeof(want_name)+(k-1)*sizeof(c),sizeof(c));
            if(drnet::valid_character(c))seats[k].character=c;else newcomers&=uint8_t(~(1u<<k));} // (the same character on every copy)
        break;}
    case Hash:{
        if(!hosting||n!=15||from<0||from>2)return;
        uint32_t f;uint64_t h;memcpy(&f,b+3,4);memcpy(&h,b+7,8);
        unsigned i=f&63;guest_hash[from+1][i]=h;guest_hash_frame[from+1][i]=f;
        compare(from+1,f);
        break;}
    case 11:case 12:case 13:case 15:ls_sync_receive(from,b,n);break; // split reports (ls_sync.h)
    }
}
static void pump(){
    p_SteamAPI_RunCallbacks();sockets->RunCallbacks();
    uint64_t now=GetTickCount64();for(auto &p:peers)poll_messages(p,now);
}
static double waited_ms;static unsigned hitches; // hitches: frames that waited over 10 ms for input (felt as a stutter)
// host: ping each guest every 250 ms; once a second set the delay from the slowest path a pad takes (guest -> host ->
// guest: half of two round trips; guest -> host: half of one), plus a frame for jitter, one step at a time
static int fixed_delay(){static const int fixed=getenv("DRTC_LS_DELAY")?atoi(getenv("DRTC_LS_DELAY")):0;return fixed;}
static uint32_t want_delay(int n){ // the delay the measured round trips ask for, with n players
    if(fixed_delay()>0)return uint32_t(std::clamp(fixed_delay(),1,int(MaxDelay)));
    double a=0,b=0;for(int k=1;k<n&&k<4;k++){double r=rough_rtt(k);if(r>a){b=a;a=r;}else if(r>b)b=r;}
    double one_way=n>2?(a+b)*.5:a*.5;
    return std::clamp<uint32_t>(uint32_t(std::ceil(one_way/16.667))+1,2,MaxDelay);
}
static void ping_guests(){uint8_t m[11]={'L','S',Ping};double t=now_ms();memcpy(m+3,&t,8);send_to_guests(m,11,-1,false);}
static void tune_delay(uint32_t f){
    if(f%15==0)ping_guests();
    if(f%60||f<120)return;
    uint32_t want=want_delay(players);
    if(fixed_delay()<=0){
        // up at once (straight to what's needed), down only after 5 s of wanting less (no flapping between two values)
        static int lower;
        if(want>delay){lower=0;}
        else if(want<delay){if(++lower<5)return;lower=0;want=delay-1;}
        else{lower=0;return;}
    }
    if(want==delay)return;
    char t[220];snprintf(t,sizeof(t),"lockstep net: frame %u: input delay %u -> %u frames (round trips %.0f %.0f %.0f ms, worst-but-one %.0f %.0f %.0f ms)",f,delay,want,rtt[1],rtt[2],rtt[3],rough_rtt(1),rough_rtt(2),rough_rtt(3));log_line(t);
    delay=want;uint8_t m[4]={'L','S',SetDelay,uint8_t(want)};send_to_guests(m,4);
}
// A player who is gone (connection closed, or silent for Patience ms) leaves at a frame every copy agrees on. The
// host picks it: the first frame it doesn't have their pad for. Every frame before it was relayed to the guests, but
// some relay may have been lost, so their last Window pads go again (reliable) ahead of the Leave: every copy then
// has the same pads for them up to that frame, and none from it on. Their survivor rejoins the team (as when
// someone leaves from the pause menu).
constexpr uint64_t Patience=20000;
static void regroup(uint32_t f);static int waiting_seat();static void remember(int k);static void join_prompt(bool show);
static void (*ls_wait_draw)(int k); // ls_menu.h: "waiting for player k+1" over this frame, shown at once
static void drop(int k,uint32_t at,const char *why){ // host
    if(k<1||k>3||left_at[k])return;
    uint32_t first=at>Window?at-Window:1,count=at-first;
    uint8_t b[9+Window*16]={'L','S',Input,uint8_t(k)};memcpy(b+4,&first,4);b[8]=uint8_t(count);
    for(uint32_t i=0;i<count;i++){const auto &p=slot(first+i).pad[k];memcpy(b+9+i*16,p.axes,12);memcpy(b+9+i*16+12,&p.buttons,4);}
    if(count)send_to_guests(b,9+count*16,-1,true);
    uint8_t m[9]={'L','S',Leave};memcpy(m+3,&at,4);m[7]=uint8_t(k);m[8]=1;send_to_guests(m,9);say(k,true);
    left_at[k]=at;
    char t[160];snprintf(t,sizeof(t),"lockstep net: player %d dropped from frame %u (%s)",k+1,at,why);log_line(t);
}
// end of frame f (inside SwapWindow): send our pad for f+1+delay, wait for everyone's pads for f+1, apply them
static void frame_end(uint32_t f){
    if(static const char *t=getenv("DRTC_TEST_STALL");t){ // TEST ONLY: "frame:ms[,frame:ms]": this copy freezes that long (a stalled PC)
        for(const char *q=t;*q;){unsigned a,ms;if(sscanf(q,"%u:%u",&a,&ms)==2&&a==f){char m[80];snprintf(m,sizeof(m),"test: stalling %u ms at frame %u",ms,f);log_line(m);Sleep(ms);}
            const char *e=strchr(q,',');if(!e)break;q=e+1;}
    }
    if(static const char *t=getenv("DRTC_TEST_CRASH");t&&f==uint32_t(atoi(t))){log_line("test: this copy dies now");TerminateProcess(GetCurrentProcess(),3);} // TEST ONLY
    // (after the run: this copy's own controller only, as before lockstep; its keyboard and mouse are events again)
    {static const bool no_pass=getenv("DRTC_LS_NO_PASS")!=nullptr;lockstep::pass_local=over&&!no_pass;} // (TEST ONLY switch)
    lockstep::Pad mine=over?lockstep::local_pad(false):use_bot&&!lsinput::test_keys(f)?bot.step():lsinput::pad(); // (ls_input.h: this player's own bindings)
    if(static const bool tk=getenv("DRTC_TEST_KEYS")!=nullptr;tk&&!over&&me>=0&&f%30==0){ // TEST ONLY: what the keys made, and where we are
        auto t=*(uint8_t**)uintptr_t(0x9e20e8+4*me);float x=0,y=0;if(t){memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);}
        char m[160];snprintf(m,sizeof(m),"test: keys f %u pad %d %d b %x at %.1f %.1f",f,mine.axes[0],mine.axes[1],mine.buttons&0x1fffff,x,y);log_line(m);}
    lsinput::test_save(f); // (TEST ONLY switch inside)
    if(over){ // after the run: everyone is in their own menus, so nothing more to share or compare
        lockstep::set_pad(0,mine,lockstep::virtual_ms());for(int k=1;k<4;k++)lockstep::set_pad(k,lockstep::Pad{},lockstep::virtual_ms());
        return;
    }
    // the game saved the run during this frame (on the road): if the host's pad for it says someone is waiting, every
    // copy stops here and the run is picked up again from that save with them in
    if(saved_now){saved_now=false;const bool r=(slot(f).pad[0].buttons&Regroup)!=0;
        // the game also saves when the last survivor dies (the run's end screen): nothing to pick back up from there
        const int alive=((int(__cdecl*)(int,int))uintptr_t(0x4b4830))(-1,1); // _team_count_loc_ex(any place, alive only)
        char t[140];snprintf(t,sizeof(t),"lockstep net: frame %u: the run was saved%s",f,!r?"":alive>0?" (someone is waiting to join)":" (no survivors left: no pick-up)");log_line(t);
        if(r&&alive>0){regroup(f);return;}}
    if(ls_menu_pad(mine,f)){ // leave the run: tell everyone which frame we stop at, then go back to our own title
        send_window(true); // (our last pads for sure, before Leave)
        uint32_t at=sent_to+1;uint8_t m[8]={'L','S',Leave};memcpy(m+3,&at,4);m[7]=uint8_t(me);
        send_up(m,8);
        over=true;quit_to_title=true;
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: I left the run (from frame %u)",f,at);log_line(t);
        return;
    }
    ls_vote_mouse(mine,use_bot); // (the pointer over a vote choice: into our pad, so every copy sees it)
    if(hosting)tune_delay(f);
    if(hosting){const int w=waiting_seat();static int was=-1;if(w!=was){was=w;char t[120];snprintf(t,sizeof(t),w>0?"lockstep net: frame %u: player %d is waiting to join":"lockstep net: frame %u: nobody waiting to join",f,w+1);log_line(t);}
        if(w>0)mine.buttons|=Regroup;}
    for(uint32_t g=sent_to+1;g<=f+1+delay;g++)store(g,me,mine); // (a longer delay: the frames between get this pad too)
    // host: a correction goes on the newest frame of our pad, one nobody has yet (ls_sync.h)
    if(hosting&&f+1+delay>sent_to){Slot &s=slot(f+1+delay);ls_sync_mark(s.pad[me],f+1+delay);}
    if(f+1+delay>sent_to)sent_to=f+1+delay;
    send_window();
    auto want=[&]{uint8_t w=0;for(int k=0;k<players;k++)if(!gone(k,f+1))w|=uint8_t(1u<<k);return w;};
    uint64_t start=GetTickCount64(),told=start,resent=start;double wait_from=now_ms();bool shown=false;
    static uint64_t last_end;if(!last_end||f<2)last_end=start; // (the last frame end: a long gap before this one is this PC freezing)
    while((slot(f+1).have&want())!=want()){
        pump();
        if((slot(f+1).have&want())==want())break;
        uint64_t now=GetTickCount64();
        if(now-resent>=15){resent=now;send_window();} // (lost on the way: send it again)
        if(now-told>2000){told=now;char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u waiting for players (have %x of %x)",f+1,slot(f+1).have,want());log_line(t);}
        if(over)return; // the host left while we waited
        // a connection that's gone, or quiet too long (longer while the run loads): the host drops that player at
        // this frame (every copy the same); a guest that lost the host ends the run
        const uint64_t patience=f<600?60000:Patience;const uint8_t missing=uint8_t(want()&~slot(f+1).have);
        if(hosting){for(int k=1;k<4;k++)if(missing&(1u<<k)){Peer &p=peers[k-1];
            if(!p.connection)drop(k,f+1,"their connection closed");
            else if(now-std::max(p.last_message,start)>patience)drop(k,f+1,"nothing from them for too long");}}
        else if(!peers[0].connection||now-std::max(peers[0].last_message,start)>patience){
            over=true;quit_to_title=true;
            left_note=start-last_end>Patience?"THIS PC FROZE TOO LONG - THE OTHERS WENT ON: YOU REJOIN AT THEIR NEXT STOP":"LOST THE CONNECTION TO THE HOST - GETTING YOU BACK IN";
            {uint32_t at=sent_to+1;uint8_t m[9]={'L','S',Leave};memcpy(m+3,&at,4);m[7]=uint8_t(me);m[8]=1;send_up(m,9);} // (if the host is still there, it stops waiting for us)
            char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: no word from the host for too long (or its connection closed); the run ends here",f+1);log_line(t);return;
        }
        // after a second: say who we're waiting for (once: the picture stays up until the frame goes on), and
        // keep the window answering Windows meanwhile
        if(!shown&&now-start>=1000&&ls_wait_draw){shown=true;int k=0;while(k<4&&!(missing&(1u<<k)))k++;ls_wait_draw(k<4?k:-1);}
        if(shown){static auto pump_events=lockstep::sdl_fn<void(__cdecl*)()>("SDL_PumpEvents");if(pump_events)pump_events();}
        Sleep(0);
    }
    last_end=GetTickCount64();
    {double w=now_ms()-wait_from;waited_ms+=w;if(w>10)++hitches;
     // a copy that ran ahead of the others moves its 60-a-second schedule back by the wait, so it settles into their
     // pace with even frames instead of hurrying to catch up and waiting again (only the pacing: game time is frames)
     auto &c=lockstep::clock_state;if(w>1)c.t0.QuadPart+=int64_t(w*double(c.freq.QuadPart)/1000.0);}
    applied=f+1;
    if(f%600==0&&f){char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u: delay %u, %u hitches, waited %.0f ms for input in the last 10 s",f,delay,hitches,waited_ms);log_line(t);waited_ms=0;hitches=0;}
    lockstep::Pad in[4];for(int k=0;k<4;k++){in[k]=k<players&&!gone(k,f+1)?slot(f+1).pad[k]:lockstep::Pad{};in[k].buttons&=~((1u<<31)|Regroup);} // (bit 31: the correction mark, not a button; Regroup: see regroup)
    {const bool r=(slot(f+1).pad[0].buttons&Regroup)!=0;if(r&&!regroup_seen)notice("SOMEONE IS JOINING - THEY'RE IN AT THE NEXT STOP ON THE ROAD");regroup_seen=r;}
    for(int k=1;k<players;k++)if(left_at[k]==f+1&&(human_mask&(1u<<k))){ // their survivor goes back to the team (_try_unjoin, eax = player)
        if(hosting)remember(k);
        uint32_t a=uint32_t(k),fn=0x42d5f0;__asm__ volatile("call *%1":"+a"(a):"r"(fn):"ecx","edx","memory","cc");
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: player %d is gone; their survivor rejoins the team (%s)",f+1,k+1,a?"ok":"kept");log_line(t);
    }
    ls_vote_step(f+1,in,players); // shared choice screens: everyone votes (the menu gets neutral pads meanwhile)
    ls_safe_pads(f+1,in); // (a safe player's pad: USE takes them back in; the game gets a still pad)
    for(int k=0;k<4;k++)lockstep::set_pad(k,in[k],lockstep::virtual_ms());
    // the run ends when the game-over screen closes: from there each player is back in their own title menus (save
    // slots, profiles), which aren't shared, so the session stops here, on the same frame on every copy
    if(((int(__cdecl*)())uintptr_t(0x4069e0))()==0x4d13f0)on_game_over=true; // _state_current: _game_over_state
    else if(on_game_over){
        over=true;char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u: the run is over; shared session ended (%u checks matched, %u split)",f,matched,mismatched);log_line(t);
        return;
    }
    { // every frame: hash, keep a copy for a split report, and compare (host) or send ours (guests)
        ls_sync_take(f);
        ls_sync_fix_point(f,(slot(f).pad[0].buttons>>31)&1); // (the host marked this frame: correct it now)
        uint32_t rng;unsigned live;uint64_t h=lockstep::state_hash(&rng,&live);
        if(hosting){unsigned i=f&63;host_hash[i]=h;host_hash_frame[i]=f;for(int k=1;k<players;k++)compare(k,f);}
        else{uint8_t m[15]={'L','S',Hash};memcpy(m+3,&f,4);memcpy(m+7,&h,8);send_raw(peers[0],m,15,false);}
        if(f%600==0){char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u hash %016llx things %u",f,(unsigned long long)h,live);log_line(t);}
    }
}
static void begin(){ // at the sync, every copy
    // a clean slate (a lobby can play run after run): inputs, leavers, checks, votes, the pause menu
    for(auto &s:ring)s=Slot{};
    over=on_game_over=quit_to_title=false;lockstep::pass_local=false;memset(left_at,0,sizeof(left_at));
    memset(seat_char,0,sizeof(seat_char));
    for(int k=1;k<players&&k<4;k++)if(!(human_mask&(1u<<k)))left_at[k]=1; // (no player in that seat: gone from the start)
    matched=mismatched=0;waited_ms=0;hitches=0;
    memset(host_hash_frame,0xff,sizeof(host_hash_frame));memset(guest_hash_frame,0xff,sizeof(guest_hash_frame));
    ls_vote_reset();ls_menu_reset();ls_sync_reset();ls_safe_reset();ls_rooms_reset();
    regrouping=saved_now=regroup_seen=false;if(hosting)for(int k=0;k<4;k++)run_id[k]=seats[k].id;
    join_prompt(false);
    // game statics a fresh boot has at 0 but a run leaves behind (each copy ends a run differently): the zombie wave
    // timer (_game_update_state), the walk sound frame (_human_anim_walk), the last sound thing, and the particles
    // (some carry callbacks that touch the game)
    *(volatile uint32_t*)0x7cbd48=0;*(volatile uint32_t*)0x7d1cf8=0;*(volatile uint32_t*)0x7cba24=0;
    // the main-event pause (0xa11640: frames the game update waits, counted down only in a run): closing a menu at the
    // title (pause-scene, 6 frames) leaves it set, and that copy alone would skip its first frames
    *(volatile uint32_t*)0xa11640=0;
    ((void(__cdecl*)())uintptr_t(0x41ef40))();
    active=true;delay=start_delay>=1&&start_delay<=MaxDelay?start_delay:Delay;sent_to=delay+1;applied=0;
    for(uint32_t f=1;f<=delay+1;f++)for(int k=0;k<players;k++)store(f,k,lockstep::Pad{});
    use_bot=getenv("DRTC_LS_BOT")!=nullptr;
    bot.rng=0x9E3779B97F4A7C15ull*uint64_t(me+3)|1;
    char t[120];snprintf(t,sizeof(t),"lockstep net: started: player %d of %d%s",me+1,players,use_bot?" (bot)":"");log_line(t);
}
// host: send the run save and GO to everyone connected, then load it here too
static bool host_start(const char *folder,int slot){
    count_players();int connected=__builtin_popcount(human_mask)-1;me=0;load_slot=slot;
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
    send_customs();send_stats();
    start_delay=want_delay(players);run_fast_text=own_fast_text();
    uint8_t go[9]={'L','S',Go,uint8_t(players),0,0,uint8_t(start_delay),human_mask,uint8_t(run_fast_text)};send_to_guests(go,9);
    char t[120];snprintf(t,sizeof(t),"lockstep net: host sent the run (%u+%u bytes) and GO to %d guests",save_len[0],save_len[1],connected);log_line(t);
    armed_start=true;start_new=false;return true;
}
// host, at START with guests in the lobby: every copy starts the new run together from its title screen, in the
// shared slot, with the lobby's characters (the seats, sent to the guests before this). Nothing is made on the host
// alone first: a run made on one copy leaves state the others don't have (the run seed, the session, the screens).
static void host_start_new(){
    count_players();int connected=__builtin_popcount(human_mask)-1;me=0;load_slot=SharedSlot;
    start_delay=want_delay(players); // (the lobby pings the guests, so the run starts at the right delay)
    memset(want_name,0,sizeof(want_name));newcomers=0;
    send_customs();send_stats();
    run_fast_text=own_fast_text();
    uint8_t go[9]={'L','S',Go,uint8_t(players),1,uint8_t(mode<0?0:mode),uint8_t(start_delay),human_mask,uint8_t(run_fast_text)};send_to_guests(go,9);
    char t[120];snprintf(t,sizeof(t),"lockstep net: host sent GO (new run) to %d guests, input delay %u",connected,start_delay);log_line(t);
    armed_start=true;start_new=true;
}
}
// Seats (from sicks/seats): player k = controller k on every copy, and a player with no character takes the first
// free teammate. Runs at each frame end on every copy, after the pads, so it is part of the simulation.
namespace lsnet {
inline uint32_t rd(uint32_t a){return *(volatile uint32_t*)uintptr_t(a);}
static uint32_t seat_slot(int k){return rd(0x9e20e8+4*k);}
static const char *name_of(int id){auto c=((uint8_t*(__cdecl*)(int))uintptr_t(0x428ae0))(id);return c?(const char*)c+28:"";} // (_chara_get: its name)
static const char *survivor_name(int k){uint32_t t=seat_slot(k);return t?name_of(int(rd(t+0x148))):"";}
static void remember(int k){ // host: the survivor seat k's player has now
    const uint64_t id=run_id[k];const char *nm=survivor_name(k);if(!id||!*nm)return;
    Played *at=nullptr;for(auto &p:played)if(p.id==id)at=&p;if(!at)for(auto &p:played)if(!p.id){at=&p;break;}
    if(!at)at=&played[0];at->id=id;snprintf(at->name,sizeof(at->name),"%s",nm);
}
static const char *recall(uint64_t id){for(auto &p:played)if(id&&p.id==id)return p.name;return "";}
// "Press START to JOIN!" (_human_buddy_join_logic, when a teammate has no player and two controllers are about): in an
// online run people join from the lobby, so the prompt is off while the run is on (only the prompt: its check jumps
// past it). Every copy the same, from the start of the run.
static void join_prompt(bool show){
    static bool hidden;if(hidden==!show)return;
    uint8_t *site=(uint8_t*)uintptr_t(0x45d5c7);static const uint8_t je[6]={0x0f,0x84,0x41,0xff,0xff,0xff},jmp[6]={0xe9,0x42,0xff,0xff,0xff,0x90};
    if(memcmp(site,show?jmp:je,6))return;
    DWORD old;if(!VirtualProtect(site,6,PAGE_EXECUTE_READWRITE,&old))return;
    memcpy(site,show?je:jmp,6);VirtualProtect(site,6,old,&old);FlushInstructionCache(GetCurrentProcess(),site,6);hidden=!show;
}
static int waiting_seat(){ // host: a seat whose player is connected, at their title and not in the run (-1: none)
    const uint64_t now=GetTickCount64();
    for(int k=1;k<4;k++){Peer &p=peers[k-1];
        if(p.connection&&p.session.phase==drnet::Phase::Ready&&seats[k].id&&wait_seen[k]&&now-wait_seen[k]<1500&&
           (k>=players||!(human_mask&(1u<<k))||left_at[k]))return k;}
    return -1;
}
static void regroup(uint32_t f){ // every copy, on the same frame (see Regroup)
    over=true;quit_to_title=true;regrouping=true;regroup_from=GetTickCount64();left_note=nullptr;
    if(hosting){
        for(int k=0;k<players&&k<4;k++)if(!gone(k,f))remember(k);
        for(int k=0;k<4;k++)snprintf(want_name[k],sizeof(want_name[k]),"%s",k==0?survivor_name(0):recall(seats[k].id));
    }
    char t[200];snprintf(t,sizeof(t),"lockstep net: frame %u: the run was saved with someone waiting to join; picking it back up from that save (%u checks matched, %u split)",f,matched,mismatched);log_line(t);
}
// The run's save (the game writes it only on the road, between stops): _word_strbuf_write opens "<slot>.save" through
// _file_open_save_write; its call there comes here first, so saved_now is set inside the frame the save happens in,
// on every copy alike, whichever script saved (the road's try-to-save, or MAIN_EVENT_DO_SAVE).
static void *__cdecl strbuf_open(const char *name){
    const size_t n=name?strlen(name):0;
    if(n>=6&&!strcmp(name+n-5,".save")&&name[n-6]>='0'&&name[n-6]<='9'&&active&&!over)saved_now=true;
    return ((void*(__cdecl*)(const char*))uintptr_t(0x403190))(name);
}
static bool patch(uintptr_t at,const uint8_t *want,const uint8_t *put,size_t n,const char *what){
    uint8_t *site=(uint8_t*)at;if(!memcmp(site,put,n))return true;
    if(memcmp(site,want,n)){char t[120];snprintf(t,sizeof(t),"lockstep net: %s: not the expected code; left alone",what);log_line(t);return false;}
    DWORD old;if(!VirtualProtect(site,n,PAGE_EXECUTE_READWRITE,&old))return false;
    memcpy(site,put,n);VirtualProtect(site,n,old,&old);FlushInstructionCache(GetCurrentProcess(),site,n);return true;
}
// TEST ONLY: DRTC_TEST_MINIMIZE="after_ms:for_ms": this copy's window is minimized that long after startup, then
// restored (a player who minimizes the game mid-run)
static volatile int test_minimized; // 1 minimized, 2 restored (logged by the frame end)
static BOOL CALLBACK own_window(HWND h,LPARAM out){DWORD pid=0;GetWindowThreadProcessId(h,&pid);
    if(pid==GetCurrentProcessId()&&IsWindowVisible(h)&&!GetWindow(h,GW_OWNER)){*(HWND*)out=h;return FALSE;}return TRUE;}
static DWORD WINAPI test_minimize(void *){
    const char *t=getenv("DRTC_TEST_MINIMIZE");const int after=atoi(t),dur=strchr(t,':')?atoi(strchr(t,':')+1):10000;
    Sleep(DWORD(after));HWND h=nullptr;EnumWindows(own_window,LPARAM(&h));if(!h)return 0;
    ShowWindow(h,SW_MINIMIZE);test_minimized=1;Sleep(DWORD(dur));ShowWindow(h,SW_RESTORE);test_minimized=2;return 0;
}
static void install(){ // at startup
    if(getenv("DRTC_TEST_MINIMIZE"))CloseHandle(CreateThread(nullptr,0,test_minimize,nullptr,0,nullptr));
    // the save hook: call _file_open_save_write -> call strbuf_open
    {const uint8_t was[5]={0xe8,0x95,0x0d,0xfc,0xff};uint8_t put[5]={0xe8};int32_t rel=int32_t(uint32_t(uintptr_t(&strbuf_open))-(0x4423f6+5));memcpy(put+1,&rel,4);
     if(patch(0x4423f6,was,put,5,"run save hook"))log_line("lockstep net: run save hook in");}
    // saveslot! keeps slots 0-7 (the game's own: 0-2 from its menus) instead of turning anything above 2 into 2: the
    // shared run lives in slot SharedSlot, so it never writes over a player's own third slot
    {const uint8_t was[2]={0x3c,0x02},put[2]={0x3c,0x07};if(patch(0x494ecf,was,put,2,"save slot range"))log_line("lockstep net: save slots 0-7");}
}
static void seats_frame(uint32_t f){
    if(rd(0xa103a4)!=0||[]{for(int k=0;k<4;k++)if(rd(0xa10570+k*0x1b4)!=uint32_t(k))return true;return false;}()){
        *(volatile uint32_t*)uintptr_t(0xa103a4)=0;((void(__cdecl*)())uintptr_t(0x47d1e0))(); // _main_update_joy_base
    }
    auto team_count=(int(__cdecl*)(int,int))uintptr_t(0x4b4830);auto team_at=(int(__cdecl*)(int,int))uintptr_t(0x4b48d0);
    if(team_count(1,1)<=0)return;
    // any seat, the host's too (left behind by the car: ls_safe.h). _cycle_set_buddy puts the character in the lead
    // seat's slot while that one is empty, whoever asked: the lead seat goes first, the others once it has a survivor.
    // Only a character with a survivor on the map (on the road it has none: the call does nothing)
    const int lead=int(rd(0x9e223c));const bool lead_empty=lead>=0&&lead<players&&lead<4&&!seat_slot(lead)&&!gone(lead,f+1);
    auto on_map=[](int c){auto ch=((void*(__cdecl*)(int))uintptr_t(0x428ae0))(c);return ch&&((void*(__cdecl*)(void*))uintptr_t(0x428a50))(ch);}; // _chara_get, _chara_thing
    auto take=[&](int k){
        if(seat_slot(k)||gone(k,f+1)||(lead_empty&&k!=lead))return; // (gone(): left_at may already hold a frame still ahead on this copy only)
        auto owned=[&](int c){for(int j=0;j<4;j++){uint32_t t=seat_slot(j);if(t&&int(rd(t+0x148))==c)return true;}return false;};
        int c=-1,best=0;for(int i=0;i<4;i++){int x=team_at(i,1);if(x<=0||owned(x)||!on_map(x))continue; // (their own first, then the first free one)
            int score=want_name[k][0]&&!strcmp(name_of(x),want_name[k])?3:x==seat_char[k]?2:1;if(score>best){best=score;c=x;}}
        if(c<0)return;
        uint32_t a=uint32_t(k),d=0,cc=uint32_t(c),fn=0x45d1f0; // _cycle_set_buddy(eax player, edx 0, ecx character)
        __asm__ volatile("call *%3":"+a"(a),"+d"(d),"+c"(cc):"r"(fn):"memory","cc");
        char t[120];snprintf(t,sizeof(t),"lockstep net: frame %u: player %d takes character %d (%s)",f,k+1,c,seat_slot(k)?"ok":"failed");log_line(t);
    };
    if(lead>=0&&lead<players&&lead<4)take(lead);
    for(int k=0;k<players&&k<4;k++)if(k!=lead)take(k);
}
// frame 2 of a run picked up after a regroup (every copy): a new player with no free teammate gets their own lobby
// character, while the team has fewer survivors than players and room for one more
static void recruit_newcomers(uint32_t f){
    int team=vm_value("team-count"),want=0;for(int k=0;k<players&&k<4;k++)if((human_mask&(1u<<k))&&!gone(k,f))want++;
    for(int k=1;k<players&&k<4;k++){
        if(!(newcomers&(1u<<k))||gone(k,f)||team>=want||team>=4)continue;
        // start-game1's recruit line, as a word (the script's if/then only works inside one). game-start.df's words are
        // gone once a saved run has loaded, so dr-recruit-party-member comes along as our own copy
        if(!((void*(__cdecl*)(void*,const char*))uintptr_t(0x4252c0))((void*)0xa3fb20,"dr-ls-recruit"))
            eval_local(": dr-ls-recruit-member depth 2 - args( chara slot before )"
                " <- chara character# 40 dr-party-action drop <- chara .recruit <- chara character# 41 dr-party-action drop"
                " <- slot team_charid@ 0= if 4 for i 1- team_charid@ <- chara character# = if"
                " 0 i 1- team_charid! <- chara character# <- slot team_charid! then next then"
                " <- chara .specialtype@ 0= if <- chara .perk@ perk-find if <- chara .applyperk then"
                " <- chara .trait@ trait-find if <- chara .applytrait then then"
                " depth <- before - 0 max for drop next ;"
                " : dr-ls-recruit dup 13 dr-party-action dup if #character swap dr-ls-recruit-member else 2drop then ;");
        recruiting=true;char c[40];snprintf(c,sizeof(c),"%d dr-ls-recruit",k);eval_local(c);recruiting=false;
        const int now=vm_value("team-count");
        char t[160];snprintf(t,sizeof(t),"lockstep net: frame %u: player %d joins with their own character (%s; team %d -> %d)",f,k+1,seats[k].character.name,team,now);log_line(t);
        team=now;
    }
}
static void frame_hook(uint32_t f){
    {static int was;if(test_minimized!=was){was=test_minimized;char t[80];snprintf(t,sizeof(t),"test: frame %u: window %s",f,was==1?"minimized":"restored");log_line(t);}}
    frame_end(f);if(!over){seats_frame(f);ls_safe_step(f);if(f==2&&newcomers){recruit_newcomers(f);newcomers=0;}}
    static const bool god=getenv("DRTC_LS_TEST_GOD")!=nullptr; // TEST ONLY (set on every copy): the team can't be hurt
    if(god&&!over)eval_local("1 to dr-god ' dr-protect foreach-team-char");
    static const char *ts=getenv("DRTC_LS_TEST_SCRIPT"); // TEST ONLY: "frame[,frame...]:script" ("!NAME": that main event), run on every copy at that frame end
    bool at=false;if(ts&&strchr(ts,':'))for(const char *q=ts;q&&q<strchr(ts,':');q=strchr(q,','),q=q?q+1:nullptr)if(uint32_t(atoi(q))==f)at=true;
    if(at){char t[160];snprintf(t,sizeof(t),"test: frame %u: script",f);log_line(t);const char *s=strchr(ts,':')+1;
        if(*s=='!'){eval_local(s+1);int ev=((int(__cdecl*)(void*))uintptr_t(0x425560))((void*)0xa3fb20);((int(__cdecl*)(int))uintptr_t(0x478190))(ev);} // "!NAME": trigger that main event
        else eval_local(s);}
    static const uint32_t tf=[]{auto s=getenv("DRTC_TEST_RNG_TRACE");return s?uint32_t(atoi(s)):0u;}(); // TEST ONLY
    if(tf){
        lockstep::rng_trace_frame=f+1;lockstep::rng_trace_on=f+2>=tf&&f<=tf;
        if(f==tf+2&&lockstep::rng_trace_len){
            char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\rng_trace.txt",save_dir);
            if(FILE *o=fopen(path,"wb")){fwrite(lockstep::rng_trace_buf,1,lockstep::rng_trace_len,o);fclose(o);}
            lockstep::rng_trace_len=0;
        }
    }
}
}
namespace lsnet{static bool loading;}
// The lobby (the owner's design): guests press READY UP (a paint blob in their colour shows on their card), the host
// presses START; once every player in the lobby is ready a 5-second countdown runs on every screen, then the run
// starts. Anyone un-readying (or the host pressing START again, or someone leaving) stops the countdown.
static void ls_lobby_go(); // party_game.h: check the seats and send GO
static void ls_lobby_draw(); // ls_menu.h
static void ls_note_overlay();static void ls_note_from_now(); // ls_menu.h: why the last run ended early
static bool at_title();
namespace lsnet{
// host: the session handler asks party action 60 first while the host is on the mode screen (party_game.h). Checked
// often: the game may put its own handler back, so a missing wrapper is put in again.
static void ensure_lobby_wrap(){
    if(!((void*(__cdecl*)(void*,const char*))uintptr_t(0x4252c0))((void*)0xa3fb20,"dr-ls-lobby-new"))
        eval_local("0 value dr-ls-lobby-original : dr-ls-lobby-new 0 60 dr-party-action if exit then dr-ls-lobby-original execute ;");
    if(!((void*(__cdecl*)(void*,const char*))uintptr_t(0x4252c0))((void*)0xa3fb20,"dr-ls-same"))eval_local(": dr-ls-same v= if 1 else 0 then ;");
    if(vm_value("' main-event-new-session >body @ ' dr-ls-lobby-new dr-ls-same")==1)return;
    eval_local("' main-event-new-session >body @ to dr-ls-lobby-original ' dr-ls-lobby-new to main-event-new-session");
    log_line("lockstep lobby: session wrapper in");
}
static int my_seat(){for(int i=0;i<4;i++)if(seats[i].id==self_id)return i;return -1;}
static void toggle_ready(){ // a guest's READY UP button
    int k=my_seat();if(hosting||!lobby_id||active||host_in_run||k<1||!peers[0].connection)return;
    bool on=!(ready_mask&(1u<<k));uint8_t m[4]={'L','S',ReadyUp,uint8_t(on)};send_raw(peers[0],m,4);
    if(on)ready_mask|=uint8_t(1u<<k);else ready_mask&=uint8_t(~(1u<<k));
    log_line(on?"lockstep lobby: ready":"lockstep lobby: not ready");
}
static uint8_t lobby_need(){ // host: the guests in the lobby
    uint8_t need=0;for(int i=0;i<3;i++)if(peers[i].connection&&peers[i].session.phase==drnet::Phase::Ready&&seats[i+1].id)need|=uint8_t(2u<<i);
    return need;
}
static void lobby_tick(){
    const bool in_lobby=ls_online&&lobby_id&&!active&&!loading&&!party_active;
    { // the title's overlay: the lobby's lines (with the note on why the last run ended, if it ended early), or the note alone
        if(static const char *tn=getenv("DRTC_TEST_NOTE");tn&&!left_note&&at_title()&&GetTickCount64()>15000){static uint64_t at0;if(!at0)at0=GetTickCount64();if(GetTickCount64()-at0>8000)left_note="TEST: WHY THE LAST RUN ENDED";} // TEST ONLY
        static bool noted;if(left_note&&!active&&at_title()){if(!noted){noted=true;ls_note_from_now();}}else if(!left_note)noted=false;
        if(in_lobby&&at_title())ls_overlay=ls_lobby_draw;else if(left_note&&!active&&at_title())ls_overlay=ls_note_overlay;
        else if(ls_overlay==ls_lobby_draw||ls_overlay==ls_note_overlay)ls_overlay=nullptr;
    }
    if(!lobby_id)mode=-1; // (kept through the start: every copy sets it as the run begins)
    if(hosting&&lobby_id&&active&&!over){ // (to anyone not in the run: it's on, they join at the next stop)
        static uint64_t told;const uint64_t now=GetTickCount64();
        if(now-told>=1000){told=now;uint8_t m[7]={'L','S',LobbyState,0,0,uint8_t(mode<0?0xff:mode),2};send_to_guests(m,7);}
    }
    if(regrouping){ready_mask=0;count_left=0;count_from=0;return;}
    if(!in_lobby){ready_mask=0;count_left=0;count_from=0;host_choosing=false;return;}
    if(back_to_title){back_to_title=false;if(hosting){
        int m=read_mode();mode=m<0?0:m;
        char t[120];snprintf(t,sizeof(t),"lockstep lobby: host chose %s (%d), back in the lobby",mode_titles[mode],m);log_line(t);
        eval_local("quit-to-title");}}

    uint64_t now=GetTickCount64();
    if(hosting){
        // everyone in the lobby ready, the host too (after picking the mode; a host alone, maybe with bots, also
        // starts this way); the host off the title (the mode page, options) isn't ready
        uint8_t need=lobby_need();ready_mask&=uint8_t(need|1);if(mode<0||!at_title())ready_mask&=uint8_t(~1u);
        bool all=mode>=0&&(ready_mask&1)&&(ready_mask&need)==need;
        if(!all){if(count_from)log_line("lockstep lobby: countdown stopped");count_from=0;}
        else if(!count_from){count_from=now;log_line("lockstep lobby: everyone is ready, countdown");}
        count_left=count_from?uint8_t(5-std::min<uint64_t>(5,(now-count_from)/1000)):0;
        if(count_from&&now-count_from>=5000){count_from=0;ready_mask=0;count_left=0;ls_lobby_go();return;}
        host_choosing=!at_title();
        {static uint64_t pinged;if(now-pinged>=250){pinged=now;ping_guests();}}
        {static uint64_t checked;if(host_choosing&&now-checked>=100){checked=now;ensure_lobby_wrap();}}
        { // TEST ONLY: DRTC_LS_TEST_CONFIRM=ms on the mode screen (each visit), then pick the next of DRTC_LS_TEST_PICK
          // (mode words, comma separated: one per visit) and press start
            static const char *tc=getenv("DRTC_LS_TEST_CONFIRM");static uint64_t since;static bool done;static int visit;
            if(!host_choosing){since=0;done=false;}
            if(tc&&!done&&host_choosing){if(!since)since=now;if(now-since>=strtoull(tc,nullptr,10)){done=true;
                if(const char *pk=getenv("DRTC_LS_TEST_PICK")){
                    char w[32]={};const char *q=pk;for(int k=0;k<visit&&strchr(q,',');k++)q=strchr(q,',')+1;
                    size_t n=strcspn(q,",");if(n<sizeof(w)){memcpy(w,q,n);int m=mode_index(w);if(m>=0)*(volatile int*)uintptr_t(ModeIndex)=m;}}
                visit++;
                log_line("test: confirm the mode screen"); // (what its Start does: gogo, then the new session)
                eval_local("MAIN_EVENT_NEW");int ev=vm_pop();
                ((void(__cdecl*)())uintptr_t(0x475110))();((int(__cdecl*)(int))uintptr_t(0x478190))(ev);}}
        }
        static uint8_t sent_mask=0xff,sent_left=0xff;static int sent_mode=-2;static bool sent_choosing;static uint64_t sent_at;
        if(ready_mask!=sent_mask||count_left!=sent_left||mode!=sent_mode||host_choosing!=sent_choosing||now-sent_at>1000){
            sent_mask=ready_mask;sent_left=count_left;sent_mode=mode;sent_choosing=host_choosing;sent_at=now;
            uint8_t m[7]={'L','S',LobbyState,ready_mask,count_left,uint8_t(mode<0?0xff:mode),uint8_t(host_choosing)};send_to_guests(m,7);
        }
    }else{ // TEST ONLY: DRTC_LS_TEST_READY=ms[,ms...]: press READY UP that long after joining (each time toggles it)
        static const char *t=getenv("DRTC_LS_TEST_READY");static uint64_t since;
        if(t&&*t&&peers[0].connection&&peers[0].session.phase==drnet::Phase::Ready&&my_seat()>0){
            if(!since)since=now;
            if(now-since>=strtoull(t,nullptr,10)){toggle_ready();t=strchr(t,',');t=t?t+1:nullptr;}
        }
    }
}
}
// Each tick before lockstep: the host starts it (tests: DRTC_LS_NET_START=ms after the first tick, once
// DRTC_LS_NET_PLAYERS (default 2) are connected; the run save from DRTC_LS_FIXTURE or the profile); every copy loads
// the run when the start arrives, and the sync in the load handler starts the clock and the input stream.
static uint64_t lsnet_watch;
static uint8_t cust_saved[256*0x2e0];static bool cust_swapped; // (the game's custom character table, 0xa116b4)
static void use_run_customs(){
    if(!lsnet::cust_have){log_line("lockstep net: no custom characters from the host; this copy keeps its own (it may split)");return;}
    uint8_t *table=(uint8_t*)uintptr_t(0xa116b4);
    if(!cust_swapped){memcpy(cust_saved,table,sizeof(cust_saved));cust_swapped=true;}
    if(!((void*(__cdecl*)(void*,const char*))uintptr_t(0x4252c0))((void*)0xa3fb20,"dr-ls-cc-save"))eval_local("0 value dr-ls-cc-save");
    eval_local("' main-event-do-save-custchars >body @ to dr-ls-cc-save ' noop to main-event-do-save-custchars"); // no saves meanwhile
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\dr-run-custchars.tmp",save_dir);
    if(FILE *f=fopen(path,"wb")){fwrite(lsnet::cust_buf,1,lsnet::cust_len,f);fclose(f);}
    eval_local("filesave{ !!sel_custchars !!clear_custchars savename-prefix \"dr-run-custchars.tmp\" .. $load-savefile !!sel_gamechars }");
    DeleteFileA(path);
    int count=0;for(int i=0;i<256;i++)if(table[i*0x2e0+28])count++;
    char t[120];snprintf(t,sizeof(t),"lockstep net: the run uses the host's custom characters (%u bytes, %d in the table)",lsnet::cust_len,count);log_line(t);
}
static void restore_customs(){
    if(!cust_swapped)return;
    memcpy((void*)uintptr_t(0xa116b4),cust_saved,sizeof(cust_saved));cust_swapped=false;
    eval_local("dr-ls-cc-save to main-event-do-save-custchars");
    int count=0;for(int i=0;i<256;i++)if(cust_saved[i*0x2e0+28])count++;
    char t[96];snprintf(t,sizeof(t),"lockstep net: this copy's own custom characters are back (%d in the table)",count);log_line(t);
}
// The run's unlocks (see stats_buf). A guest only: the host plays on its own.
static bool stats_swapped;
static void stats_path(char (&path)[MAX_PATH],const char *name){snprintf(path,sizeof(path),"%s\\%s",save_dir,name);}
static uint32_t read_text(const char *name,char *buf,uint32_t size){
    char path[MAX_PATH];stats_path(path,name);uint32_t n=0;
    if(FILE *f=fopen(path,"rb")){n=uint32_t(fread(buf,1,size-1,f));if(fgetc(f)!=EOF)n=0;fclose(f);}
    buf[n]=0;return n;
}
static void use_run_stats(){
    if(hosting)return;
    if(!lsnet::stats_have||!lsnet::stats_len){log_line("lockstep net: no unlocks from the host; this copy keeps its own (it may split)");return;}
    eval_local("gstats{ save }"); // this copy's own, on disk as they are now
    char own[MAX_PATH],kept[MAX_PATH];stats_path(own,"gstats.save");stats_path(kept,"dr-own-gstats.save");
    // (a kept file already there is this player's own from a run that never finished: it stays the one to go back to)
    if(GetFileAttributesA(kept)==INVALID_FILE_ATTRIBUTES&&!CopyFileA(own,kept,TRUE)){
        log_line("lockstep net: cannot keep this copy's own unlocks aside; it keeps them for the run (it may split)");return;
    }
    FILE *f=fopen(own,"wb");if(!f){log_line("lockstep net: cannot write the run's unlocks; this copy keeps its own (it may split)");return;}
    bool ok=fwrite(lsnet::stats_buf,1,lsnet::stats_len,f)==lsnet::stats_len;ok=fclose(f)==0&&ok;
    stats_swapped=true;eval_local("gstats{ load }");
    char t[120];snprintf(t,sizeof(t),"lockstep net: the run uses the host's unlocks (%u bytes%s)",lsnet::stats_len,ok?"":", WRITE FAILED");log_line(t);
}
// A copy that crashed or was closed mid-run: its own file is still aside. Put it back (what that run earned is lost).
static void recover_own_stats(){
    char own[MAX_PATH],kept[MAX_PATH];stats_path(own,"gstats.save");stats_path(kept,"dr-own-gstats.save");
    if(stats_swapped||GetFileAttributesA(kept)==INVALID_FILE_ATTRIBUTES)return;
    if(MoveFileExA(kept,own,MOVEFILE_REPLACE_EXISTING)){eval_local("gstats{ load }");log_line("lockstep net: put back this copy's own unlocks (kept aside by a run that didn't finish)");}
}
// One line of gstats.save: "<number> gstats{ ' <name> } <to".
static bool stat_line(const char *line,char (&name)[64],long long &v){
    return sscanf(line,"%lld gstats{ ' %63s } <to",&v,name)==2;
}
static bool stat_of(const char *text,const char *name,long long &v){
    for(const char *l=text;*l;){
        char n[64];long long x;
        if(stat_line(l,n,x)&&!strcmp(n,name)){v=x;return true;}
        l=strchr(l,'\n');if(!l)break;l++;
    }
    return false;
}
static bool starts_with(const char *s,const char *p){return !strncmp(s,p,strlen(p));}
static bool ends_with(const char *s,const char *p){size_t a=strlen(s),b=strlen(p);return a>=b&&!strcmp(s+a-b,p);}
// A stat that went from s (the host's, at the start) to e (at the end of the run): the player's own value o after it.
static bool merge_stat(const char *n,long long s,long long e,long long &o){
    if(e==s)return false;
    static const char *const options[]={"vacuum-","storm-","carfinder-","screenshake-","flashytext-","sycadiff-","ZOMBOP_CAP",
        "newschecked","twitter-","oldstats-","bugfix-","old-"};
    for(auto p:options)if(starts_with(n,p))return false; // settings: the player's own
    long long was=o;
    if(ends_with(n,"-streak")&&!starts_with(n,"best-"))o=e>s?o+(e-s):e; // a win adds to the streak, a loss ends it
    else if(starts_with(n,"total-")||starts_with(n,"wins-")||!strcmp(n,"toilets-opened")||!strcmp(n,"ugnome-found")){if(e>s)o+=e-s;}
    else if(!strcmp(n,"zombo-point"))o=std::max(0LL,o+(e-s));
    else if(e>s)o=std::max(o,e); // unlocks and records (perk-, trait-, ugnome-, best-, tutorial-done, ...)
    return o!=was;
}
static char stats_end[65536],stats_own[65536],stats_out[70000];
static void restore_stats(){
    if(auto e=getenv("DRTC_LS_TEST_EARN"))eval_local(e); // TEST ONLY: script run on the run's stats before they're merged
    eval_local("gstats{ save }"); // the run's values (the host's, and what the run changed)
    stats_swapped=false;
    read_text("gstats.save",stats_end,sizeof(stats_end));
    uint32_t own=read_text("dr-own-gstats.save",stats_own,sizeof(stats_own));
    if(!own){log_line("lockstep net: this copy's own unlocks are missing; it keeps the run's");return;}
    static char start[sizeof(lsnet::stats_buf)+1];memcpy(start,lsnet::stats_buf,lsnet::stats_len);start[lsnet::stats_len]=0;
    size_t out=0;int changed=0;char names[200]="";bool fits=true;
    for(const char *l=stats_own;*l;){
        const char *nl=strchr(l,'\n');size_t len=nl?size_t(nl-l+1):strlen(l);
        char n[64];long long o,s,e;
        if(stat_line(l,n,o)&&stat_of(start,n,s)&&stat_of(stats_end,n,e)&&merge_stat(n,s,e,o)){
            const char *rest=strchr(l,' '); // " gstats{ ' name } <to" and the line end, as they were
            out+=snprintf(stats_out+out,sizeof(stats_out)-out,"%lld",o);
            size_t r=len-size_t(rest-l);if(out+r<sizeof(stats_out)){memcpy(stats_out+out,rest,r);out+=r;}else fits=false;
            changed++;if(strlen(names)+strlen(n)+2<sizeof(names)){if(*names)strcat(names," ");strcat(names,n);}
        }else if(out+len<sizeof(stats_out)){memcpy(stats_out+out,l,len);out+=len;}else fits=false;
        l+=len;
    }
    char path[MAX_PATH],kept[MAX_PATH],tmp[MAX_PATH];stats_path(path,"gstats.save");stats_path(kept,"dr-own-gstats.save");stats_path(tmp,"dr-gstats-merge.tmp");
    bool ok=false;
    if(fits&&out<sizeof(stats_out)-16)if(FILE *f=fopen(tmp,"wb")){ok=fwrite(stats_out,1,out,f)==out;ok=fclose(f)==0&&ok;ok=ok&&MoveFileExA(tmp,path,MOVEFILE_REPLACE_EXISTING);}
    if(!ok){DeleteFileA(tmp);ok=MoveFileExA(kept,path,MOVEFILE_REPLACE_EXISTING);changed=0;*names=0;} // (at least the own file, as it was)
    else DeleteFileA(kept);
    eval_local("gstats{ load }");
    char t[320];snprintf(t,sizeof(t),"lockstep net: this copy's own unlocks are back%s; %d earned in the run added%s%s",ok?"":" (FAILED)",changed,*names?": ":"",names);log_line(t);
}
static void ls_net_tick(){
    lsnet::lobby_tick();
    if(static const bool fm=getenv("DRTC_TEST_FIND_MOUSE")!=nullptr;fm){ // TEST ONLY: where the game keeps the mouse (fake moves, then a .bss search)
        static int n;static std::vector<uint32_t> a;n++;
        auto move=[](int x,int y){lockstep::Event e=lockstep::event(0x400,0);uint32_t w=1;memcpy(e.b+8,&w,4);memcpy(e.b+20,&x,4);memcpy(e.b+24,&y,4);lockstep::push(e);};
        const uint32_t lo=0x50c000,hi=0xa41000;auto mem=(const uint32_t*)uintptr_t(lo);size_t cnt=(hi-lo)/4;
        static std::vector<uint32_t> z;if(n==380)z.assign(mem,mem+cnt);
        if(n==400)move(123,77);
        if(n==430)a.assign(mem,mem+cnt);
        if(n==440)move(201,55);
        if(n==470){
            for(size_t i=0;i<cnt;i++)if(z[i]==0&&a[i]!=0&&a[i]==mem[i]&&a[i]<0x10000){char m[100];snprintf(m,sizeof(m),"test: mouse flag? %08x: 0 -> %08x",unsigned(lo+i*4),a[i]);log_line(m);}
            auto is=[](uint32_t v,float want){float f;memcpy(&f,&v,4);return int32_t(v)==int32_t(want)||(std::isfinite(f)&&std::fabs(f-want)<.01f);};
            for(size_t i=0;i<cnt;i++){uint32_t A=a[i],B=mem[i];if(A==B)continue;
                const char *what=is(A,123)&&is(B,201)?"x":is(A,77)&&is(B,55)?"y":nullptr;
                float fa,fb;memcpy(&fa,&A,4);memcpy(&fb,&B,4);
                bool ratio=!what&&std::isfinite(fa)&&std::isfinite(fb)&&fa>1&&fb>1&&(std::fabs(fb/fa-201.f/123)<.01f||std::fabs(fb/fa-55.f/77)<.01f);
                if(what||ratio){char m[120];snprintf(m,sizeof(m),"test: mouse candidate %08x: %08x -> %08x (%g -> %g) %s",unsigned(lo+i*4),A,B,fa,fb,what?what:"scaled");log_line(m);}}
        }
    }
    {static bool checked;if(!checked&&at_title()){checked=true;recover_own_stats();}}
    if(stats_swapped&&at_title()&&!lsnet::loading&&(!lsnet::active||lsnet::over))restore_stats();
    if(cust_swapped&&(lsnet::over||(!lsnet::active&&!lsnet::loading&&!lsnet::armed_start)))restore_customs();
    if(lsinput::swapped&&(lsnet::over||!lockstep::clock_state.active))lsinput::leave(); // (the run is over: own controls)
    static const char *at=getenv("DRTC_LS_NET_START");static uint64_t first;static bool sent;
    if(at&&hosting&&lobby_id&&!sent){
        uint64_t now=GetTickCount64();if(!first)first=now;
        int want=getenv("DRTC_LS_NET_PLAYERS")?atoi(getenv("DRTC_LS_NET_PLAYERS")):2,ready=1;
        for(int i=0;i<3;i++)if(peers[i].connection&&peers[i].session.phase==drnet::Phase::Ready&&seats[i+1].id)ready++;
        if(now-first>=strtoull(at,nullptr,10)&&ready>=want){sent=true;const char *fx=getenv("DRTC_LS_FIXTURE");lsnet::host_start(fx?fx:save_dir,0);}
    }
    if(lsnet::quit_to_title){lsnet::quit_to_title=false;eval_local("quit-to-title");log_line("lockstep net: back to the title");}
    // the shared run is over and this copy is back at the title: lockstep is off (the clock keeps running locally, so
    // the game's time never jumps), the main mod and the lobby run again, and the next START begins a new run
    if(lsnet::active&&lsnet::over&&at_title()){lsnet::active=false;ls_overlay=nullptr;lsnet::join_prompt(true);log_line("lockstep net: the shared run is closed; back in the lobby");}
    // this copy can load a run now: at its title for half a second with no main events queued (a copy that has just
    // quit a run still has the run's last events in the queue; loading on top of them starts it somewhere else)
    static uint64_t title_since;if(at_title()&&*(volatile int*)0xa1163c==0){if(!title_since)title_since=GetTickCount64();}else title_since=0;
    const bool idle=title_since&&GetTickCount64()-title_since>=500&&!lsnet::active&&!lsnet::loading&&!stats_swapped&&!cust_swapped;
    if(!hosting&&lobby_id&&idle&&!lsnet::armed_start&&peers[0].connection&&peers[0].session.phase==drnet::Phase::Ready){
        static uint64_t told;if(GetTickCount64()-told>=500){told=GetTickCount64();uint8_t m[3]={'L','S',lsnet::JoinWait};lsnet::send_raw(peers[0],m,3);}
    }
    if(lsnet::regrouping&&hosting&&idle&&!lsnet::armed_start){ // the host, back at its title: the run again from its save
        lsnet::regrouping=false;
        lsnet::newcomers=0;for(int k=1;k<4;k++)if(peers[k-1].connection&&peers[k-1].session.phase==drnet::Phase::Ready&&seats[k].id&&!lsnet::want_name[k][0])lsnet::newcomers|=uint8_t(1u<<k);
        uint8_t m[lsnet::NamesBytes]={'L','S',lsnet::Names};memcpy(m+3,lsnet::want_name,sizeof(lsnet::want_name));m[3+sizeof(lsnet::want_name)]=lsnet::newcomers;
        for(int k=1;k<4;k++)memcpy(m+4+sizeof(lsnet::want_name)+(k-1)*sizeof(drnet::Character),&seats[k].character,sizeof(drnet::Character));
        lsnet::send_to_guests(m,sizeof(m));
        char t[200];snprintf(t,sizeof(t),"lockstep net: picking the run back up: survivors %s / %s / %s / %s",lsnet::want_name[0],lsnet::want_name[1],lsnet::want_name[2],lsnet::want_name[3]);log_line(t);
        if(!lsnet::host_start(save_dir,lsnet::SharedSlot)){lsnet::left_note="COULDN'T PICK THE RUN BACK UP (NO SAVE)";log_line("lockstep net: no save to pick the run back up from");}
    }
    { // (any way the connection went, once this guest has been in touch with the host in this lobby)
        static uint64_t in_touch;
        if(!hosting&&lobby_id&&peers[0].connection&&peers[0].session.phase==drnet::Phase::Ready)in_touch=lobby_id;
        if(!hosting&&lobby_id&&lobby_id==in_touch&&!peers[0].connection&&!ls_reconnect_from&&!lsnet::active)ls_reconnect_from=GetTickCount64();
    }
    if(ls_reconnect_from&&!hosting&&!lsnet::active){ // a guest that lost the host: connect again while the lobby is there
        const uint64_t now=GetTickCount64();static uint64_t tried;
        if(!lobby_id)ls_reconnect_from=0;
        else if(peers[0].connection&&peers[0].session.phase==drnet::Phase::Ready){ls_reconnect_from=0;log_line("lockstep net: back in touch with the host");
            if(lsnet::left_note){lsnet::left_note="THE CONNECTION DROPPED FOR A MOMENT - YOU'RE BACK IN TOUCH WITH THE HOST";ls_note_from_now();}}
        else if(now-ls_reconnect_from>60000){ls_reconnect_from=0;lsnet::left_note="COULDN'T GET BACK IN TOUCH WITH THE HOST";ls_note_from_now();log_line("lockstep net: no way back to the host; leaving the lobby");leave();}
        else if(!peers[0].connection&&now-tried>=3000){tried=now;log_line("lockstep net: connecting to the host again");reconnect_owner();}
    }
    if(lsnet::regrouping&&!hosting&&!lsnet::active&&GetTickCount64()-lsnet::regroup_from>60000){
        lsnet::regrouping=false;lsnet::left_note="THE HOST DIDN'T PICK THE RUN BACK UP";log_line("lockstep net: no run from the host after the regroup");
    }
    if(lsnet::armed_start&&(hosting||idle)){ // (a guest still on its way back to the title loads once it's there)
        lsnet::armed_start=false;lsnet::loading=true;
        use_run_customs(); // (before the run starts: the game shuffles them into the run's pool at its start)
        use_run_stats();
        char slot[24];snprintf(slot,sizeof(slot),"%d saveslot!",lsnet::load_slot);
        ls_sync_armed=true;ls_sync_new=lsnet::start_new;lockstep::init_pin=ls_init_pin;ls_bind_sync();
        ((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)(slot);
        if(lsnet::start_new){
            // what start-the-actual-game-here does (game-select.df: gogo, then MAIN_EVENT_NEW), done directly; the
            // clock starts inside the new-session handler, and start-game1 recruits the seats' characters
            log_line("lockstep net: starting the new run (the clock starts inside the new-session handler)");
            lsnet::apply_mode(lsnet::mode); // the host's mode, the same on every copy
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
static void ls_pointer_restore(); // ls_menu.h
static void ls_net_frame_hook(uint32_t f){ls_pointer_restore();lsnet::frame_hook(f);ls_net_mode=true;ls_experiment_frame(f);} // (+ the test logs and tools)
static void ls_rings_install(); // ls_menu.h
static void ls_net_begin(){lsnet::loading=false;lsnet::begin();ls_rings_install();ls_safe_install();ls_rooms_install();}
// Each player's own camera, and their own survivor drawn ahead (drawing only). The game's camera (_camera 0xa10340)
// is part of the simulation (which zombies are on screen, spawns, room links), so it stays the shared one; while the
// room is drawn it is swapped for this player's own camera on their survivor, and put back right after. A player in
// a room other than the shown one (ls_rooms.h: anyone takes doors) gets that room drawn, with its map and lighting.
// Latency hiding: our pads take effect `delay` frames after they are pressed, so our survivor is drawn where those
// pads (already sent, not applied yet) will take it. The game's walking has momentum: each frame the speed moves part
// of the way to where the stick points (v += a*stick - b*v; measured: b about 0.1, top speed a/b about 0.9 a frame,
// and a stick change shows in the position 2 frames on, which is the pads up to `applied`). a and b are learned from
// how our survivor really moves (injuries, characters, loads), and the pads not applied yet are stepped through the
// same rule from the current speed. A wall we're pushing into isn't predicted through, and the drawn lead eases to
// each new guess, so a wrong guess (a zombie in the way) fades instead of snapping. Only the drawing moves: the real
// position is put back right after, so nothing in the simulation sees it. DRTC_LS_NO_PREDICT=1 turns it off.
namespace lsview {
static float x,y;static bool have;static float saved[9];static bool swapped;
static uint8_t *moved;static float real[2];static uint32_t logged_frame;
static float last_pos[2],vel[2],lead[2],shown_lead[2];static bool have_vel,blocked[2];static uint32_t last_frame;static uint8_t *last_thing;
// the momentum rule, fitted by least squares over the recent frames (older ones count less and less)
static double fs[5];static float ka=.09f,kb=.1f;
// walls we've stopped against lately (in this room, for 10 s): the drawing doesn't run past them
struct Wall{int axis;float side,at,across;uint64_t until;};static Wall walls[8];static int wall_next;static uint8_t wall_room;
static void remember_wall(int a,float side,const float p[2]){
    uint64_t now=GetTickCount64();
    for(auto &w:walls)if(w.until>now&&w.axis==a&&w.side==side&&std::fabs(w.at-p[a])<.5f&&std::fabs(w.across-p[1-a])<4.f){w.at=p[a];w.across=p[1-a];w.until=now+10000;return;}
    walls[wall_next++%8]={a,side,p[a],p[1-a],now+10000};
}
static void stop_at_walls(const float p[2],float l[2]){
    uint64_t now=GetTickCount64();
    for(const auto &w:walls){
        if(w.until<=now)continue;int a=w.axis;
        if(std::fabs(p[1-a]+l[1-a]-w.across)>6.f||(l[a]>0?1.f:-1.f)!=w.side||w.side*(w.at-p[a])<-.5f)continue;
        if(w.side*(p[a]+l[a])>w.side*w.at)l[a]=std::max(0.f,w.side*(w.at-p[a]))*w.side;
    }
}
static void stick(const lockstep::Pad &p,float out[2]){
    float sx=std::abs(p.axes[0])>8000?p.axes[0]/32767.f:0.f,sy=std::abs(p.axes[1])>8000?p.axes[1]/32767.f:0.f;
    if(p.buttons&(1u<<13))sx=-1;if(p.buttons&(1u<<14))sx=1;if(p.buttons&(1u<<11))sy=-1;if(p.buttons&(1u<<12))sy=1;
    float l=std::sqrt(sx*sx+sy*sy);if(l>1){sx/=l;sy/=l;}out[0]=sx;out[1]=sy;
}
static uint8_t *mine(){
    if(!lsnet::active||lsnet::over||lsnet::me<0||lsnet::me>3)return nullptr;
    auto t=*(uint8_t**)uintptr_t(0x9e20e8+4*lsnet::me);
    if(!t||!(t[4]==*(uint8_t*)0x9d6294||ls_rooms_draw(t))||ls_safe_kind(lsnet::me))return nullptr; // (safe: the shared camera, on whoever leads)
    static const uint8_t *fell;static uint64_t fell_at; // (dead: 2 s on where they fell, then the shared camera, as when safe)
    if(!ls_rooms_dead(t)){fell=nullptr;return t;}
    const uint64_t now=GetTickCount64();if(fell!=t){fell=t;fell_at=now;}
    return now-fell_at<2000?t:nullptr;
}
static void fit(float s,float v0,float v1){ // one sample: v1 - v0 = a*s - b*v0
    float d=v1-v0;
    fs[0]+=double(s)*s;fs[1]+=double(s)*-v0;fs[2]+=double(v0)*v0;fs[3]+=double(d)*s;fs[4]+=double(d)*-v0;
}
static void solve(){
    double det=fs[0]*fs[2]-fs[1]*fs[1];
    if(fs[0]<1.0||fs[2]<.05||det<1e-6)return; // not enough of both kinds yet: keep the last values
    double a=(fs[3]*fs[2]-fs[4]*fs[1])/det,b=(fs[0]*fs[4]-fs[1]*fs[3])/det;
    if(a>.005&&a<3&&b>.02&&b<1){ka=float(a);kb=float(b);}
}
// once a frame: what our last applied pad did to our survivor, then where the pads still to come will take it
static void update(uint8_t *t,uint32_t frame){
    float p[2];memcpy(p,t+0x2c,8);
    const uint32_t now=std::max(lsnet::applied,frame+1); // (the pads in the position we see: up to this one)
    float s_now[2],s_before[2];stick(lsnet::slot(now).pad[lsnet::me],s_now);stick(lsnet::slot(now-1).pad[lsnet::me],s_before);
    bool next=t==last_thing&&frame==last_frame+1;
    float v[2]={next?p[0]-last_pos[0]:0.f,next?p[1]-last_pos[1]:0.f};
    if(t[4]!=wall_room){wall_room=t[4];for(auto &w:walls)w.until=0;}
    if(!next||std::fabs(v[0])>8.f||std::fabs(v[1])>8.f){ // a new room, a respawn, a jump: start over from standing
        v[0]=v[1]=0;have_vel=false;lead[0]=lead[1]=shown_lead[0]=shown_lead[1]=0;
    }else{
        for(double &q:fs)q*=.995;
        for(int a=0;a<2;a++){
            blocked[a]=std::fabs(s_now[a])>.3f&&std::fabs(s_before[a])>.3f&&(s_now[a]>0)==(s_before[a]>0)&&std::fabs(v[a])<.02f;
            if(blocked[a])remember_wall(a,s_now[a]>0?1.f:-1.f,p);
            if(have_vel&&!blocked[a]&&std::fabs(v[a]-vel[a])<1.5f&&(std::fabs(v[a])>.005f||std::fabs(vel[a])>.005f))fit(s_now[a],vel[a],v[a]);
        }
        solve();have_vel=true;
    }
    memcpy(vel,v,8);memcpy(last_pos,p,8);last_frame=frame;last_thing=t;
    float w[2]={vel[0],vel[1]},l[2]={0,0};
    for(uint32_t g=now+1;g<=lsnet::sent_to&&g<=now+lsnet::MaxDelay;g++){
        float s[2];stick(lsnet::slot(g).pad[lsnet::me],s);
        for(int a=0;a<2;a++){
            w[a]+=ka*s[a]-kb*w[a];
            if(blocked[a]&&(s[a]>0)==(s_now[a]>0)&&std::fabs(s[a])>.3f)w[a]=0; // still pushing into the wall
            l[a]+=w[a];
        }
    }
    float len=std::sqrt(l[0]*l[0]+l[1]*l[1]);if(len>24.f){l[0]*=24.f/len;l[1]*=24.f/len;}
    stop_at_walls(p,l);
    memcpy(lead,l,8);
    for(int a=0;a<2;a++)shown_lead[a]+=(lead[a]-shown_lead[a])*.5f;
}
static void begin(){
    swapped=false;moved=nullptr;
    const bool drive=lsnet::active&&!lsnet::over&&lsnet::me>=0&&lsnet::me<4&&ls_safe_kind(lsnet::me)==4; // (driving: the camera on the car)
    auto t=drive?ls_safe_car():mine();if(!t){have=false;ls_rooms_draw_begin(nullptr);return;}
    const uint32_t frame=lockstep::clock_state.frame;
    if(!drive&&(frame!=last_frame||t!=last_thing))update(t,frame);
    float tx,ty;memcpy(&tx,t+0x2c,4);memcpy(&ty,t+0x30,4);
    static const bool off=getenv("DRTC_LS_NO_PREDICT")!=nullptr;
    if(!drive&&!off&&(shown_lead[0]||shown_lead[1])){memcpy(real,t+0x2c,8);tx+=shown_lead[0];ty+=shown_lead[1];memcpy(t+0x2c,&tx,4);memcpy(t+0x30,&ty,4);moved=t;}
    if(static const bool vl=getenv("DRTC_TEST_VIEW_LOG")!=nullptr;vl&&frame!=logged_frame&&frame>600&&frame<1500){ // TEST ONLY
        logged_frame=frame;float rx,ry,ang;memcpy(&rx,(moved?real:(float*)(t+0x2c)),4);memcpy(&ry,(moved?real+1:(float*)(t+0x30)),4);memcpy(&ang,t+0x164,4);
        const auto &p=lsnet::slot(frame).pad[lsnet::me];
        char m[240];snprintf(m,sizeof(m),"test: view f %u real %.2f %.2f drawn %.2f %.2f cam %.2f %.2f ang %.3f gain %.3f %.3f pend %u applied %u ax %d %d %d %d b %x lead %.2f %.2f blk %d %d",
            frame,rx,ry,tx,ty,x,y,ang,ka,kb,lsnet::sent_to-frame,lsnet::applied,p.axes[0],p.axes[1],p.axes[2],p.axes[3],p.buttons&0x1fffff,lead[0],lead[1],blocked[0],blocked[1]);log_line(m);
    }
    static uint8_t room;if(t[4]!=room){room=t[4];have=false;}
    if(!have||std::fabs(tx-x)>400||std::fabs(ty-y)>400){x=tx;y=ty;have=true;} // a new room or a respawn: no slide
    else{x+=(tx-x)*.18f;y+=(ty-y)*.18f;}
    memcpy(saved,(void*)0xa10340,sizeof(saved));
    {float sx=x,sy=y;ls_rooms_shake(sx,sy);memcpy((void*)0xa10340,&sx,4);memcpy((void*)0xa10344,&sy,4);}swapped=true; // (+ this PC's own shake)
    ls_rooms_draw_begin(t);
}
static void end(){
    ls_rooms_draw_end();
    if(moved)memcpy(moved+0x2c,real,8);moved=nullptr;
    if(swapped)memcpy((void*)0xa10340,saved,sizeof(saved));swapped=false;
}
}
