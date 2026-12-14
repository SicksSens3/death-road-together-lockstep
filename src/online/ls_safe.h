// Exits are safe zones (lockstep; the owner's design). A player who walks off an open map edge, onto a door out of a
// location with no outside, or into the car is safe: their survivor is hidden where they left (can't be seen, hit or
// pushed), they watch the others, and USE takes them back in. The game only leaves once every living player is safe:
// a 3-second countdown, cancelled if anyone steps back in, then the game's own "yes, leave" (no vote). If the leader
// goes safe, the lead passes to a player still searching, so the group keeps going through doors with them.
// The game's own exit checks only look at the leader and open a leave menu for everyone; in a lockstep run they are
// replaced by the per-player checks here. All of it runs at frame ends from the synced pads, the same on every copy.
// The car (the owner's ask): the first player in the car drives it, and leads while they do (the game drives its car
// as its leader: input inside it, the car's menu car-logic.df START THE CAR / FLOOR IT! / HONK / GET OUT, its words,
// the AI teammates piling in). Their pad goes to the game, the car's timer runs as them (mission_game.h thing_timer,
// ls_rooms.h as_driver), and the menu shows on their screen only (ls_rooms.h). Anyone else
// who gets in rides along (USE beside the car gets them in, USE again out). Nothing leaves on its own while someone
// sits in the car: when the driver floors it and the car reaches the map's edge, it goes. Players in the car or safe
// at an exit come along; a living player still out on the map is LEFT BEHIND: their survivor leaves the team (the
// game's own _game_chara_decruit, as "booted out of the group"), and the player takes a free teammate at the next stop
// if there is one (ls_net.h seats_frame), else watches until one joins.
namespace lssafe {
using lsnet::rd;using lsnet::seat_slot;
enum Kind:uint8_t{None,Edge,Door,Car};
static const char *const kind_name[4]={"none","edge","door","car"};
constexpr uint32_t CountFrames=180,HoldFrames=30,RearmFrames=20;
// hidden while safe: nocollide, nopick, unseen, invisible, noshadow, no_hit, no_do_damage, no_shoot (THING bytes)
static const int Flag[8]={0x0d,0x11,0x12,0x13,0x14,0x27a,0x27b,0x27d};
struct Seat{uint8_t kind;bool armed,want_out;uint32_t since,touch;uint8_t room,flags[8];float pin[2],back[2],hist[32][2];float sx,sy;lockstep::Pad last;bool was_in_car,stay;uint32_t press_use,push;float push_dir[2];uint32_t use_at;};
static Seat seat[4];static uint32_t frame,countdown_at,walk,location,car_walk;static bool installed; // walk: walking frames this location (tests)
static bool test_pulse; // (TEST ONLY: the drive test moving the car's menu: logged every frame)
static bool car_gone;static int drove=-1;static uint32_t drive_from,said_drive;static int8_t car_was; // the car reached the edge with a driver; who drives, since
static void log_safe(const char *s){char t[600];snprintf(t,sizeof(t),"lockstep safe: frame %u: %s",frame,s);log_line(t);}
static uint8_t *thing_of(int k){return (uint8_t*)uintptr_t(seat_slot(k));}
// _human_is_dead: a survivor's character's health (+0x140) at 0 (their +0x254 is only "above 1 health": 0 while they
// bleed at 1, counted down below)
static bool alive(const uint8_t *t){return t&&!FN(0x45d0f0,int,const uint8_t*)(t);}
static bool walking(){return state()==0x4d1400;}
static const bool off=getenv("DRTC_LS_NO_SAFE")!=nullptr; // (TEST ONLY: the game's own exits, as before)
static const bool no_exit=getenv("DRTC_LS_TEST_NO_EXIT")!=nullptr; // (TEST ONLY: no exit works; everyone stays)
static bool running(){return !off&&lsnet::active&&!lsnet::over&&lsnet::players>=1;}
// (gone as of the next frame, whose pads every copy has by now: left_at itself is set when the Leave arrives, to a
// frame still ahead, so some copies would know a few frames before others)
static bool present(int k){return k<lsnet::players&&k<4&&!lsnet::gone(k,frame+1)&&alive(thing_of(k));}
static int leader(){int i=int(rd(0x9e223c));return i>=0&&i<4?i:0;}
static void set_leader(int k){
    auto t=thing_of(k);if(!t)return;
    FN(0x446a00,void,int)(k);FN(0x4549d0,void,uint8_t*)(t); // _leader_set_playerid, _leader_thing_sync
    char s[80];snprintf(s,sizeof(s),"the lead goes to player %d",k+1);log_safe(s);
}
// a script, leaving the game's selected room as it was (map{ } can change it; what the next frame starts with must
// not depend on whether this PC drew a frame in between)
static void eval_kept(const char *script){
    int room=FN(0x47d310,int,void)();eval_local(script);int now=FN(0x47d310,int,void)();
    if(now!=room){FN(0x47d2e0,int,int)(room);static int said;if(said++<3){char m[120];snprintf(m,sizeof(m),"the script left room %d selected (was %d): put back",now,room);log_safe(m);}}
}
// a script word run as this survivor (`player` is the leader's seat; it points at them for the call)
static void as_player(uint8_t *t,const char *script){
    auto slot=(uint8_t**)uintptr_t(0x9e20e8+4*leader());auto keep=*slot;*slot=t;eval_kept(script);*slot=keep;
}
static int script_value(uint8_t *t,const char *script){
    auto slot=(uint8_t**)uintptr_t(0x9e20e8+4*leader());auto keep=*slot;*slot=t;eval_kept(script);int v=lsnet::vm_pop();*slot=keep;return v;
}
static uint8_t *car(){return *(uint8_t**)uintptr_t(0x7ccd20);} // _vehicle: the location's car (mission.vehicle; 0: none)
static bool inside(const uint8_t *t){return t&&(t[0x54]||t[0x55]);}
// who drives: the first living player who climbed into the car and is still in it (-1: nobody)
static int driver(){
    int d=-1;
    for(int k=0;k<lsnet::players&&k<4;k++)if(seat[k].kind==Car&&present(k)&&inside(thing_of(k))&&(d<0||seat[k].since<seat[d].since))d=k;
    return d;
}
static void go_safe(int k,Kind kind){
    Seat &s=seat[k];auto t=thing_of(k);if(!t||s.kind)return;
    s.kind=kind;s.since=frame;s.want_out=false;s.room=t[4];
    memcpy(s.pin,t+0x2c,8);memcpy(s.back,s.hist[(frame-HoldFrames)&31],8); // (where they were half a second ago: inside)
    if(kind!=Car)for(int i=0;i<8;i++){s.flags[i]=t[Flag[i]];t[Flag[i]]=1;}
    char m[120];snprintf(m,sizeof(m),"player %d is safe (%s) at %.1f,%.1f room %d",k+1,kind_name[kind],s.pin[0],s.pin[1],s.room);log_safe(m);
    countdown_at=0;
}
static void back_in(int k,bool to_pin){
    Seat &s=seat[k];auto t=thing_of(k);Kind kind=Kind(s.kind);if(!kind)return;
    s.kind=None;s.armed=false;s.touch=frame;s.want_out=false;
    if(t&&kind==Car){if(t[0x54]||t[0x55])as_player(t,"car-get-out");}
    else if(t){
        for(int i=0;i<8;i++)t[Flag[i]]=s.flags[i];
        const float *p=to_pin?s.pin:s.back;memcpy(t+0x2c,p,8);memcpy(t+0x20,p,8);memset(t+0x38,0,8);
    }
    char m[80];snprintf(m,sizeof(m),"player %d is back in (%s)",k+1,kind_name[kind]);log_safe(m);
}
// the game's own edge check (mission-events.df edge-leave-check: an open edge of the outside, 16 px) as this survivor,
// while their stick pushes out through it
static bool at_edge(int k,uint8_t *t){
    if(no_exit||t[4]!=0||t[0x54]||t[0x55]||(seat[k].sx==0&&seat[k].sy==0))return false;
    if(!script_value(t,"mission{ edge-leave-check }"))return false;
    seat[k].touch=frame;
    float x,y,sx=seat[k].sx,sy=seat[k].sy;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);
    if(y<16)return sy<-.3f;if(x<16)return sx<-.3f;return sx>.3f||sy>.3f;
}
// _game_follow_link (thing, tile, tx, ty), from mission_game.h's hook of both its calls: a survivor of ours on a door
// out of a location with no outside (the game's "leave this location?" for its leader) is safe instead; a safe
// survivor follows no links. true: handled here (the game's link isn't followed)
static bool follow_link(uint8_t *t,uint8_t *tile){
    if(!running()||!t)return false;
    int k=-1;for(int i=0;i<lsnet::players&&i<4;i++)if(thing_of(i)==t)k=i;
    if(k<0)return false;
    if(seat[k].kind)return true;
    if(tile&&tile[0xfa]==0&&*(uint16_t*)(tile+0xfc)&&rd(0x9dfbec)&&alive(t)&&walking()){
        seat[k].touch=frame;if(seat[k].armed&&!no_exit)go_safe(k,Door);return true;
    }
    return false;
}
// the leader's edge (0x13) and the car driving off with the leader in it (0x1b, the mission's end): in a run, only
// this file leaves
static void __cdecl post_edge(int ev){if(!running())FN(0x478190,void,int)(ev);}
static void __cdecl post_car_end(int ev){
    if(!running()){FN(0x478190,void,int)(ev);return;}
    if(driver()>=0){if(!car_gone){car_gone=true;log_safe("the car reached the edge with its driver");}return;} // (the frame end takes everyone along)
    static uint32_t said;if(frame-said>600||said>frame){said=frame;log_safe("the car reached the edge (waits for everyone)");}
}
// _game_thing_cyoa (target, hero) from _handle_use_commands: a thing's USE word runs at once, and the car's (car-logic.df
// cyoa-car: GET IN / GET OUT) acts on `player`, the leader. A player using the car runs it as themselves.
static void __cdecl thing_cyoa(uint8_t *target,uint8_t *hero){
    auto native=[&]{FN(0x4555a0,void,uint8_t*,uint8_t*)(target,hero);};
    if(!running()||!target||!hero){native();return;}
    int k=-1;for(int i=0;i<lsnet::players&&i<4;i++)if(thing_of(i)==hero)k=i;
    if(k<0||k==leader()){native();return;}
    auto c=car(); // (mission.vehicle@ is the car's thing id in the scripts, not its address: _vehicle is)
    if(!c||c!=target){native();return;}
    auto slot=(uint8_t**)uintptr_t(0x9e20e8+4*leader());auto keep=*slot;*slot=hero;native();*slot=keep;
    char m[60];snprintf(m,sizeof(m),"player %d used the car",k+1);log_safe(m);
}
// the word driveout (car-logic.df car-go_: FLOOR IT held long enough): the car heads for the map's edge
static void __cdecl driveout_word(void *vm){
    FN(0x4524f0,void,void*)(vm); // _game_vehicle_driveout
    if(!running())return;
    const int d=driver();if(d<0||said_drive==location+1)return;said_drive=location+1;
    char m[60];snprintf(m,sizeof(m),"player %d floors it",d+1);log_safe(m);
    if(lsnet::me!=d){char n[80];snprintf(n,sizeof(n),"PLAYER %d IS DRIVING OFF!",d+1);lsnet::notice(n);}
}
static bool redirect(uint32_t site,uint32_t expect,void *to,const char *what){
    auto p=(uint8_t*)uintptr_t(site);int32_t rel;memcpy(&rel,p+1,4);
    if((p[0]!=0xE8&&p[0]!=0xE9)||site+5+rel!=expect){char m[120];snprintf(m,sizeof(m),"lockstep safe: %s not found",what);log_line(m);return false;}
    DWORD old;if(!VirtualProtect(p,5,PAGE_EXECUTE_READWRITE,&old))return false;
    rel=int32_t(uint32_t(uintptr_t(to))-(site+5));memcpy(p+1,&rel,4);
    VirtualProtect(p,5,old,&old);FlushInstructionCache(GetCurrentProcess(),p,5);return true;
}
static void install(){
    if(installed)return;installed=true;
    bool ok=redirect(0x4678a7,0x478190,(void*)&post_edge,"edge event");
    ok&=redirect(0x4bcb4a,0x478190,(void*)&post_car_end,"car end");
    ok&=redirect(0x4646c8,0x4555a0,(void*)&thing_cyoa,"use word");
    ok&=redirect(0x4a3670,0x4524f0,(void*)&driveout_word,"drive out");
    log_line(ok?"lockstep safe: in":"lockstep safe: partly in");
}
static void reset(){memset(seat,0,sizeof(seat));for(auto &s:seat){s.armed=true;s.was_in_car=true;}countdown_at=walk=location=car_walk=0;car_gone=false;drove=-1;drive_from=said_drive=0;car_was=0;}
static bool pressed(const lockstep::Pad &now,const lockstep::Pad &was,uint32_t bit){return (now.buttons&bit)&&!(was.buttons&bit);}
// at the end of frame f-1 with everyone's pads for frame f (after the vote): a safe player's pad is theirs alone (USE
// takes them back in); the game gets a still pad for them
static void pads(uint32_t f,lockstep::Pad *in){
    const int drv=running()&&walking()?driver():-1;
    static const int hold=getenv("DRTC_TEST_DRIVE")?atoi(getenv("DRTC_TEST_DRIVE")):-1; // TEST ONLY: "N[:D]": the driver, after N frames driving,
    static const int downs=[]{const char *s=getenv("DRTC_TEST_DRIVE"),*c=s?strchr(s,':'):nullptr;return c?atoi(c+1):0;}(); // moves the car's menu down D times, then holds USE
    for(int k=0;k<4;k++){
        Seat &s=seat[k];const lockstep::Pad p=in[k];
        if(pressed(p,s.last,1u<<0))s.use_at=f;
        float sx=std::abs(p.axes[0])>8000?p.axes[0]/32767.f:0.f,sy=std::abs(p.axes[1])>8000?p.axes[1]/32767.f:0.f;
        if(p.buttons&(1u<<13))sx=-1;if(p.buttons&(1u<<14))sx=1;if(p.buttons&(1u<<11))sy=-1;if(p.buttons&(1u<<12))sy=1;
        s.sx=sx;s.sy=sy;
        if(s.press_use){s.press_use--;in[k]=lockstep::Pad{};if((s.press_use/8)&1)in[k].buttons|=1u;} // (TEST ONLY: DRTC_LS_TEST_SAFE "seat u")
        if(s.push&&walking()){s.push--;in[k]=lockstep::Pad{};in[k].axes[0]=int16_t(s.push_dir[0]*32000);in[k].axes[1]=int16_t(s.push_dir[1]*32000);} // (TEST ONLY: DRTC_TEST_DOOR_WALK)
        if(s.kind&&running()&&walking()&&k==drv){ // the driver: their pad works the game's car menu
            if(hold>=0&&k==drove&&f-drive_from>=uint32_t(hold)){const uint32_t at=f-drive_from-uint32_t(hold);in[k]=lockstep::Pad{};s.use_at=0; // (TEST ONLY)
                test_pulse=at<uint32_t(downs)*16+4;if(at<uint32_t(downs)*16){if(at%16<6){in[k].axes[1]=32767;in[k].buttons|=1u<<12;}}else in[k].buttons|=1u;} // (stick and d-pad down)
        }
        else if(s.kind&&running()&&walking()){
            static const bool scripted=getenv("DRTC_LS_TEST_SAFE")!=nullptr; // (TEST ONLY: the bots press USE at random)
            if(!scripted&&pressed(p,s.last,1u<<0)&&f-s.since>=HoldFrames)s.want_out=true;
            in[k]=lockstep::Pad{};
        }
        s.last=p;
    }
}
// TEST ONLY: DRTC_LS_TEST_SAFE="location.frame:seat[,...]" (the location's walking frames, counted from 0 per
// location left the safe way): seat (1-4) goes safe at the edge kind where they stand; "-seat" steps them back in;
// "seat c" puts them in the car (the game's .enter)
static void test(){
    static const char *ts=getenv("DRTC_LS_TEST_SAFE");if(!ts)return;
    for(const char *q=ts;q&&*q;){
        bool by_car=*q=='v';uint32_t loc=uint32_t(atoi(q)),at=uint32_t(atoi(by_car?q+1:strchr(q,'.')?strchr(q,'.')+1:q));const char *c=strchr(q,':');if(!c)break;int k=atoi(c+1);auto has=[&](char x){const char *h=strchr(c,x);return h&&(!strchr(c,',')||h<strchr(c,','));};bool car=has('c'),use=has('u'),door=has('d'),stay=has('n');
        if(by_car?at==car_walk:loc==location&&at==walk){
            int i=std::abs(k)-1;if(k==9){i=-1;for(int j=0;j<lsnet::players&&j<4;j++)if(j!=leader()&&present(j)&&!seat[j].kind){i=j;break;}k=i+1;} // (9: the first living player who doesn't lead)
            if(k==-9){i=-1;for(int j=0;j<4;j++)if(seat[j].kind==Car){i=j;break;}k=-(i+1);} // (-9: whoever sits in the car)
            auto t=i>=0&&i<4?thing_of(i):nullptr;
            if(t&&k>0&&stay){seat[i].stay=true;seat[i].armed=false;char m[60];snprintf(m,sizeof(m),"test: player %d uses no exits",k);log_safe(m);}
            else if(t&&k>0&&door){static const char *d=getenv("DRTC_LS_TEST_DOOR");float p[2]={0,0};if(d)sscanf(d,"%f,%f",&p[0],&p[1]);
                memcpy(t+0x2c,p,8);memcpy(t+0x20,p,8);memset(t+0x38,0,8);char m[80];snprintf(m,sizeof(m),"test: player %d onto the door at %.0f,%.0f",k,p[0],p[1]);log_safe(m);}
            else if(t&&k>0&&use){ // (beside the car, then USE pressed a few times: the game's own car menu)
                auto v=lssafe::car();
                if(v){float p[2];memcpy(p,v+0x2c,8);p[1]+=18;memcpy(t+0x2c,p,8);memcpy(t+0x20,p,8);memset(t+0x38,0,8);seat[i].press_use=60;}
                char m[80];snprintf(m,sizeof(m),"test: player %d beside the car (%s), pressing USE",k,v?"found":"no car");log_safe(m);
            }
            else if(t&&k>0&&car){seat[i].stay=false;seat[i].armed=true;as_player(t,"mission.vehicle@ player .enter");char m[60];snprintf(m,sizeof(m),"test: player %d into the car",k);log_safe(m);}
            else if(t&&k>0)go_safe(i,Edge);
            else if(t&&k<0)seat[i].want_out=true;
        }
        q=strchr(q,',');if(q)q++;
    }
}
// TEST ONLY: DRTC_TEST_DOOR_WALK="[L.]F,seat[:nth][,...]": at walking frame F of location L (default 0), that seat stands just
// inside the nearest door of their room and walks into it for 2 s
static bool door_walk(int k,int nth){ // (false: not yet, still in the car; nth: 0 the nearest door, 1 the next...)
    auto t=thing_of(k);if(!t)return true;if(*(uint16_t*)(t+0x54))return false;
    const int keep=FN(0x47d2e0,int,int)(t[4]),w=FN(0x47d580,int,void)(),h=FN(0x47d590,int,void)();
    float px,py;memcpy(&px,t+0x2c,4);memcpy(&py,t+0x30,4);
    int dir=-1,bx=0,by=0,to=0,linked=0;float best=1e30f;
    int taken[8][2],ntaken=0; // (the nearer doors passed over: their tiles and the tiles beside them)
    for(int pass=0;pass<=nth;pass++){
    if(pass){if(dir<0||ntaken==8)break;taken[ntaken][0]=bx;taken[ntaken++][1]=by;dir=-1;best=1e30f;}
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        bool near_taken=false;for(int j=0;j<ntaken;j++)if(std::abs(x-taken[j][0])<=2&&std::abs(y-taken[j][1])<=2)near_taken=true;
        if(near_taken)continue;
        auto tile=FN(0x47d730,uint8_t*,int,int)(x,y);
        if(!tile||!(tile[0]==15||(tile[0]==16&&int8_t(tile[0xe8])<=0)))continue;
        if(tile[0xfa]==0&&*(uint16_t*)(tile+0xfc)&&rd(0x9dfbec))continue; // (a door out of a location with no outside: an exit)
        float d=(x*16+8-px)*(x*16+8-px)+(y*16+8-py)*(y*16+8-py);
        if(d<best){best=d;bx=x;by=y;dir=tile[0xfb]&3;to=tile[0xfa];linked=*(uint16_t*)(tile+0xfc)!=0;}
    }
    }
    FN(0x47d2e0,int,int)(keep);
    char m[160];
    if(dir<0){snprintf(m,sizeof(m),"test: no door in room %d for player %d",t[4],k+1);log_safe(m);return true;}
    const float *d=(const float*)0x4d6e60+2*dir;float p[2]={bx*16+8-d[0]*24,by*16+8-d[1]*24};
    memcpy(t+0x2c,p,8);memcpy(t+0x20,p,8);memset(t+0x38,0,8);seat[k].push=120;seat[k].push_dir[0]=d[0];seat[k].push_dir[1]=d[1];
    snprintf(m,sizeof(m),"test: player %d walks into the door at tile %d,%d of room %d (to room %d%s, dir %d)",k+1,bx,by,t[4],to,linked?"":", not made yet",dir);log_safe(m);
    return true;
}
// a living player still out on the map when the driver leaves: their survivor leaves the team where they stand
static void left_behind(int k,int d){
    auto t=thing_of(k);const int id=*(const int*)(t+0x148);
    static int status=-1;if(status<0){eval_kept("TEAM_STATUS_GOOD_LEFT");status=lsnet::vm_pop();}
    char s[160];snprintf(s,sizeof(s),"%d #character .name@ \" is LEFT BEHIND!\" .. blurbevent",id);eval_kept(s);
    FN(0x449390,void,int,int)(id,status); // _game_chara_decruit (the game's "booted out of the group": off the team)
    *(volatile uint32_t*)uintptr_t(0x9e20e8+4*k)=0; // (and they no longer have a survivor: as after a death, they watch, don't
    // vote, and take a free teammate when there is one, lsnet::seats_frame)
    char m[120];snprintf(m,sizeof(m),"player %d is left behind by player %d (character %d, status %d)",k+1,d+1,id,status);log_safe(m);
    char n[80];
    if(lsnet::me==k)snprintf(n,sizeof(n),"PLAYER %d DROVE OFF WITHOUT YOU!",d+1);
    else if(lsnet::me==d)snprintf(n,sizeof(n),"YOU LEFT PLAYER %d BEHIND!",k+1);
    else snprintf(n,sizeof(n),"PLAYER %d LEFT PLAYER %d BEHIND!",d+1,k+1);
    lsnet::notice(n);
}
// everyone out (the countdown), or the driver's car at the map's edge (driven: those still out are left behind)
static void leave(bool driven=false){
    bool car=false,edge=false;int out=-1;
    for(int k=0;k<lsnet::players&&k<4;k++)if(present(k)&&seat[k].kind){if(seat[k].kind==Car)car=true;if(seat[k].kind==Edge)edge=true;if(out<0||seat[k].kind==Car)out=k;}
    if(driven){car=true;out=driver();}
    if(out<0)return;
    uint8_t *lead=thing_of(out);uint8_t room=driven&&lssafe::car()?lssafe::car()[4]:*(uint8_t*)0x9d6294;
    if(driven&&leader()!=out)set_leader(out); // (first: the team's leader is never someone who leaves the team)
    int left=0;
    for(int k=0;k<lsnet::players&&k<4;k++){
        if(driven&&present(k)&&!seat[k].kind&&!inside(thing_of(k))){left_behind(k,out);left++;continue;}
        if(!seat[k].kind)continue;
        bool in_car=seat[k].kind==Car;
        if(!in_car)back_in(k,true);else seat[k].kind=None;
        auto t=thing_of(k);if(!t)continue;
        if(t[4]!=room&&!t[0x54]&&!t[0x55]){float x,y;memcpy(&x,lead+0x2c,4);memcpy(&y,lead+0x30,4);FN(0x448990,void,uint8_t*,int,int,int)(t,room,int(x),int(y));}
        if(car&&!in_car&&alive(t))as_player(t,"mission.vehicle@ player .enter");
    }
    if(leader()!=out)set_leader(out);
    location++;walk=0;
    for(auto &s:seat){s.armed=false;s.touch=frame;}
    int car_on_map=0;if(!car){eval_kept("mission.vehicle@");car_on_map=lsnet::vm_pop();}
    char m[120];
    if(driven)snprintf(m,sizeof(m),"player %d drives off (%d left behind)",out+1,left);
    else snprintf(m,sizeof(m),"everyone is out: leaving (%s)",car?"the car":car_on_map&&edge?"on foot; the car stays: the game asks":edge?"the edge":"the door");
    log_safe(m);
    if(car)FN(0x478190,void,int)(0x1b);                       // MAIN_EVENT_MISSION_END: as when the car drives off
    else if(car_on_map&&edge)FN(0x478190,void,int)(0x13);     // the game's own leave menu: it warns the car is left
    else eval_local("mission{ walk-try-end-mission }");       // the game's "Yes, let's go"
}
// every frame end, on every copy (after the seats)
static void step(uint32_t f){
    frame=f;
    if(!running())return;
    // (in the car: only climbing in counts; a location starts with everyone in it, driving in)
    bool in_car[4];for(int k=0;k<4;k++){auto t=thing_of(k);in_car[k]=!t||t[0x54]||t[0x55]||!walking();bool was=seat[k].was_in_car;seat[k].was_in_car=in_car[k];in_car[k]=in_car[k]&&!was;if(t)memcpy(seat[k].hist[f&31],t+0x2c,8);}
    if(!walking()){countdown_at=0;return;}
    if(++walk==1){char m[160];auto c=car();float x=0,y=0;if(c){memcpy(&x,c+0x2c,4);memcpy(&y,c+0x30,4);}
        eval_kept("mission.vehicle@");const int id=lsnet::vm_pop();
        snprintf(m,sizeof(m),"location %u: walking (car %s at %.0f,%.0f room %d; mission.vehicle %d, its thing %s)",location,c?"here":"none",x,y,c?c[4]:-1,id,
            c&&id>0&&id<int(lockstep::ThingCount)&&c==(uint8_t*)uintptr_t(0x9632e0+id*0x304)?"is _vehicle":"differs");log_safe(m);}
    if(static const bool dl=getenv("DRTC_TEST_DRIVE")!=nullptr;dl&&(walk%30==0||test_pulse)&&driver()>=0)if(auto c=car()){ // TEST ONLY: the car menu while someone drives
        eval_kept("menucount menuselect menuticks mission.vehicle@ .stun@");const int stun=lsnet::vm_pop(),ticks=lsnet::vm_pop(),sel=lsnet::vm_pop(),cnt=lsnet::vm_pop();
        float x,y,vx;memcpy(&x,c+0x2c,4);memcpy(&y,c+0x30,4);memcpy(&vx,c+0x38,4);
        auto dt=thing_of(driver());
        char m[300];snprintf(m,sizeof(m),"test: drive: player %d (lead %d, actioncmd %x was %x, pad %x %d), car state %d at %.0f,%.0f vx %.2f, menu %d items sel %d ticks %d, car stun %d, menu lines hidden here %u",
            driver()+1,leader()+1,dt?*(const uint32_t*)(dt+0x260):0u,dt?*(const uint32_t*)(dt+0x264):0u,lockstep::pads[driver()].buttons,int(lockstep::pads[driver()].axes[1]),int(int8_t(c[0x23a])),x,y,vx,cnt,sel,ticks,stun,lsrooms::menu_hid);lsrooms::menu_hid=0;log_safe(m);}
    if(car_gone){car_gone=false;if(driver()>=0){leave(true);return;}}
    if(static const char *tr=getenv("DRTC_TEST_ROOM");tr&&location==0){ // TEST ONLY: "F,seat,room": that seat into that room at walking frame F, then a log every 30 frames
        int F=0,k=0,r=0;sscanf(tr,"%d,%d,%d",&F,&k,&r);
        if(int(walk)==F&&k>=1&&k<=4)if(auto t=thing_of(k-1)){float x,y;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);
            FN(0x448990,void,uint8_t*,int,int,int)(t,r,int(x),int(y));char m[120];snprintf(m,sizeof(m),"test: player %d into room %d (of %d) at %.0f,%.0f",k,r,*(int*)0x9e04e0,x,y);log_safe(m);}
        if(int(walk)>=F-60&&int(walk)<=F+600&&walk%30==0){char m[200];int n=snprintf(m,sizeof(m),"test: view %d sel %d lead %d",*(int*)0x9d6294,FN(0x47d310,int,void)(),leader());
            for(int j=0;j<lsnet::players&&j<4;j++)if(auto t=thing_of(j)){float x,y;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);n+=snprintf(m+n,sizeof(m)-n," | p%d room %d %.1f,%.1f",j+1,t[4],x,y);}
            log_safe(m);}
    }
    if(static const char *dw=getenv("DRTC_TEST_DOOR_WALK");dw) // TEST ONLY (door_walk)
        for(const char *q=dw;q&&*q;){int L=0,F=atoi(q);const char *c=strchr(q,',');if(!c)break;int k=atoi(c+1)-1;
            if(const char *d=strchr(q,'.');d&&d<c){L=atoi(q);F=atoi(d+1);}
            static uint32_t done[4]={~0u,~0u,~0u,~0u}; // (the location each seat's walk was done in)
            const char *nx=strchr(c+1,',');const char *col=strchr(c+1,':');const int nth=col&&(!nx||col<nx)?atoi(col+1):0;
            if(int(location)==L&&int(walk)>=F&&k>=0&&k<4&&done[k]!=location&&door_walk(k,nth))done[k]=location;
            q=strchr(c+1,',');if(q)q++;}
    if(static const char *pd=getenv("DRTC_TEST_PDUMP");pd)if(static const char *dir=getenv("DRTC_TEST_PDUMP_DIR");dir) // TEST ONLY: "F/F...": the particle pool to DIR at those frames
        for(const char *q=pd;q&&*q;){if(uint32_t(atoi(q))==f){char path[400];snprintf(path,sizeof(path),"%s\\pdump_p%d_%u.bin",dir,lsnet::me+1,f);
            if(FILE *o=fopen(path,"wb")){fwrite((const void*)uintptr_t(0x6e3dc0),1,0x20+1024*0xe8,o);fclose(o);}}q=strchr(q,'/');if(q)q++;}
    if(static const char *pn=getenv("DRTC_TEST_PNUDGE");pn&&uint32_t(atoi(pn))==f){ // TEST ONLY: this copy's rain drops moved a pixel (its particles alone differ)
        int n=0;for(int i=0;i<1024&&n<50;i++){auto p=(uint8_t*)uintptr_t(0x6e3de0+i*0xe8);if(*(uint32_t*)(p+0xd4)==0x44fbe0){*(float*)(p+0x14)+=1.f;n++;}}
        char m[80];snprintf(m,sizeof(m),"test: %d rain drops moved on this copy",n);log_safe(m);}
    if(static const char *ra=getenv("DRTC_TEST_RAIN");ra)*(volatile float*)0x9d62b0=float(atof(ra)); // TEST ONLY: the weather's rain, every walking frame (every copy)
    if(static const char *hu=getenv("DRTC_TEST_HURT");hu) // TEST ONLY: "L.F,seat,damage[/...]": _human_hit at walking frame F of location L
        for(const char *q=hu;q&&*q;){int L=0,F=0,k=0,d=0;
            if(sscanf(q,"%d.%d,%d,%d",&L,&F,&k,&d)==4&&int(location)==L&&int(walk)==F&&k>=1&&k<=4)if(auto t=thing_of(k-1)){
                FN(0x45dab0,void,uint8_t*,int)(t,d);char m[120];snprintf(m,sizeof(m),"test: player %d hit for %d in room %d: health %d",k,d,t[4],FN(0x45c800,int,const uint8_t*)(t));log_safe(m);}
            q=strchr(q,'/');if(q)q++;}
    for(int k=0;k<4;k++)if(seat[k].push&&seat[k].push%10==0)if(auto t=thing_of(k)){ // TEST ONLY: where a walk into a door goes
        float x,y;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);char m[160];
        snprintf(m,sizeof(m),"test: door walk p%d at %.1f,%.1f room %d stick %.2f,%.2f (%u left) view %d lead %d",k+1,x,y,t[4],*(float*)(t+0x16c),*(float*)(t+0x170),seat[k].push,*(int*)0x9d6294,leader()+1);log_safe(m);}
    if(static const char *rl=getenv("DRTC_TEST_ROOM_LOG");rl&&walk%60==0){ // TEST ONLY: where everyone is, every second
        char m[480];int n=snprintf(m,sizeof(m),"test: rooms: view %d (of %d) lead %d",*(int*)0x9d6294,*(int*)0x9e04e0,leader()+1);
        for(int j=0;j<lsnet::players&&j<4;j++)if(auto t=thing_of(j)){float x,y;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);n+=snprintf(m+n,sizeof(m)-n," | p%d room %d %.0f,%.0f health %d swaps %u",j+1,t[4],x,y,FN(0x45c800,int,const uint8_t*)(t),lsrooms::swaps[j]);lsrooms::swaps[j]=0;}
        n+=snprintf(m+n,sizeof(m)-n," | here: room %d, sounds muted %u turned %u (x%.2f), particles hidden %u, shakes %u, rain %.2f drops %u",lsrooms::my_room(),lsrooms::muted,lsrooms::turned,lsrooms::turned?lsrooms::turned_by/lsrooms::turned:0.f,lsrooms::hid,lsrooms::shakes,*(float*)0x9d62b0,lsrooms::rained);lsrooms::muted=lsrooms::hid=lsrooms::turned=lsrooms::shakes=lsrooms::rained=0;lsrooms::turned_by=0;
        log_safe(m);}
    {static const bool ts=getenv("DRTC_LS_TEST_SAFE")!=nullptr;if(ts){eval_kept("mission.vehicle@");if(lsnet::vm_pop())car_walk++;}} // (TEST ONLY: "v250" = 250 walking frames with the car there)
    test();
    int players=std::min(lsnet::players,4);
    for(int k=0;k<players;k++){
        Seat &s=seat[k];auto t=thing_of(k);
        if(!present(k)){if(s.kind&&s.kind!=Car&&t)back_in(k,true);s.kind=None;continue;}
        if(s.kind==Car&&!t[0x54]&&!t[0x55]){s.kind=None;s.armed=false;s.touch=f;log_safe("a player left the car");}
        if(s.kind&&s.want_out){back_in(k,false);continue;}
        if(s.kind&&s.kind!=Car){
            if(t[4]!=s.room){s.room=t[4];memcpy(s.pin,t+0x2c,8);memcpy(s.back,s.pin,8);} // (the group went through a door)
            memcpy(t+0x2c,s.pin,8);memcpy(t+0x20,s.pin,8);memset(t+0x38,0,8);
            for(int i=0;i<8;i++)t[Flag[i]]=1;
            continue;
        }
        if(s.kind)continue;
        if(!s.armed&&!s.stay&&f-s.touch>RearmFrames)s.armed=true;
        if(t[0x54]||t[0x55]){if(in_car[k]&&s.armed)go_safe(k,Car);continue;}
        if(at_edge(k,t)&&s.armed)go_safe(k,Edge);
    }
    // someone driving: the car's own GET IN is off (its menu is the driver's), so USE beside it gets a player in
    const int d=driver();
    if(d>=0)if(auto c=car())for(int k=0;k<players;k++){
        auto t=thing_of(k);if(k==d||!present(k)||seat[k].kind||seat[k].stay||seat[k].use_at!=f||inside(t)||t[4]!=c[4])continue; // (stay: TEST ONLY, no exits)
        float dx,dy;memcpy(&dx,c+0x2c,4);memcpy(&dy,c+0x30,4);dx-=*(const float*)(t+0x2c);dy-=*(const float*)(t+0x30);
        if(dx*dx+dy*dy>=48.f*48.f)continue;
        as_player(t,"mission.vehicle@ player .enter");
        char m[80];snprintf(m,sizeof(m),"player %d gets in (player %d drives)",k+1,d+1);log_safe(m);
    }
    if(auto c=car()){const int8_t st=int8_t(c[0x23a]); // (.anim.state: 1 started)
        if(d>=0&&st==1&&car_was!=1){char m[60];snprintf(m,sizeof(m),"player %d started the car",d+1);log_safe(m);
            if(lsnet::me!=d&&!(lsnet::me>=0&&lsnet::me<4&&seat[lsnet::me].kind==Car)){char n[80];snprintf(n,sizeof(n),"PLAYER %d STARTED THE CAR!",d+1);lsnet::notice(n);}}
        car_was=st;}else car_was=0;
    if(d!=drove){drove=d;drive_from=f;if(d>=0){char m[60];snprintf(m,sizeof(m),"player %d drives",d+1);log_safe(m);}else log_safe("nobody drives");}
    // the lead: the driver's while someone drives (the game drives its car as its leader: their input works in it, the
    // car's menu and words act on them, and the AI teammates get in with them), else someone still searching
    int l=leader();
    if(d>=0){if(l!=d)set_leader(d);}
    else if(seat[l].kind)for(int k=0;k<players;k++)if(present(k)&&!seat[k].kind){set_leader(k);break;}
    int searching=0,safe=0;bool riding=false;
    for(int k=0;k<players;k++)if(present(k)){if(seat[k].kind){safe++;if(seat[k].kind==Car)riding=true;}else searching++;}
    if(riding||!safe||searching){if(countdown_at){countdown_at=0;log_safe("countdown off");}return;} // (someone in the car: the driver leaves)
    if(!countdown_at){countdown_at=f;log_safe("everyone living is safe: leaving in 3 s");}
    else if(f-countdown_at>=CountFrames){countdown_at=0;leave();}
}
}
static void ls_safe_pads(uint32_t f,lockstep::Pad *in){lssafe::pads(f,in);}
static void ls_safe_step(uint32_t f){lssafe::step(f);}
static int ls_safe_kind(int k){return k>=0&&k<4&&lssafe::running()?(lssafe::seat[k].kind==lssafe::Car&&k==lssafe::drove?4:lssafe::seat[k].kind):0;} // (4: driving)
static int ls_safe_driver(){return lssafe::running()?lssafe::driver():-1;}
static uint8_t *ls_safe_car(){return lssafe::car();}
static int ls_safe_out(){int n=0;if(lssafe::running())for(int k=0;k<lsnet::players&&k<4;k++)if(lssafe::present(k)&&!lssafe::seat[k].kind&&!lssafe::inside(lssafe::thing_of(k)))n|=1<<k;return n;} // (players still out on the map)
static int ls_safe_left(){return lssafe::countdown_at&&lssafe::running()?int(lssafe::CountFrames-(lssafe::frame-lssafe::countdown_at)):-1;}
// a player's own survivor in a run: the game's follower logic (copy the leader in and out of the car) doesn't pull
// someone walking into the car, or someone who climbed in back out. (Arriving, still in the car: it lets them out.)
static bool ls_safe_player(uint8_t *t){
    if(!t||!lssafe::running())return false;
    for(int k=0;k<lsnet::players&&k<4;k++)if(lssafe::thing_of(k)==t)return !(t[0x54]||t[0x55])||lssafe::seat[k].kind==lssafe::Car;
    return false;
}
static bool ls_safe_link(uint8_t *t,void *tile){return lssafe::follow_link(t,(uint8_t*)tile);}
static void ls_safe_reset(){lssafe::reset();}
static void ls_safe_install(){lssafe::install();}
