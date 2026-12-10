// Lockstep votes (included by online.cpp after vote_game.h). When the shared run shows a choice screen (an event, a
// location, the map, the car...), every player votes with their own controller: up/down moves their cursor, A locks
// a vote, B takes it back. All of this runs on every copy at the same frame end from the same synced pads, so every
// copy counts the same votes, rolls the same dice and applies the same winner; nothing extra goes over the network.
// While a vote is open the native menu doesn't see the pads (no one player decides for the rest).
// Most votes wins; a tie for the most is settled by a d20 roll-off (the main mod's dice art). A screen with a single
// choice (OK, CONTINUE) is no vote: no paint tags, and it goes on as soon as anyone presses A or clicks it. Fifteen
// seconds after the first vote, players who haven't voted are skipped.
namespace lsvote {
namespace dice=eventvote::dice;namespace paint=eventvote::paint;
constexpr uint32_t SkipAfter=15*60;                                // frames after the first vote
constexpr uint32_t DiceFrames=drvote::RollDuration*60/1000+12;     // the roll-off plays out before the winner applies
constexpr uint32_t MarkFrames=12;                                  // the last vote mark lands before the winner applies
struct Choice {int index;uint8_t *button;};
static uint32_t id,first_vote,decided_at;                            // id: the frame the ballot opened (0: none open)
static int cursor[4],picks[4],winner=-1;static uint8_t members;static bool applied,tie;
static lockstep::Pad last[4];
static Choice choices[8];static int count;
static void reset(){id=first_vote=decided_at=0;winner=-1;members=0;applied=tie=false;count=0;memset(last,0,sizeof(last));}

static uint32_t rd(uint32_t a){return *(volatile uint32_t*)uintptr_t(a);}
static void log_vote(const char *s){char t[220];snprintf(t,sizeof(t),"lockstep vote: %s",s);log_line(t);}
static int position(int index){for(int i=0;i<count;i++)if(choices[i].index==index)return i;return -1;}
static int position_of(const uint8_t *b){for(int i=0;i<count;i++)if(choices[i].button==b)return i;return -1;}
static int button(void *ptr,int event);
// the choices are on screen: the text has finished typing out (what _cyoa_btn_choice checks before drawing them)
// (the same test the native choice button makes before drawing, _cyoa_btn_choice at 0x4329e0: typed >= length, no pause,
// no text box animating; reading other counters let the tags show on hidden buttons while a question was still typing)
static bool shown(){return *(volatile int*)0xa61478>=*(volatile int*)0xa6147c&&!*(volatile int*)0xa11644&&!*(volatile int*)0xa61830;}

// the choice buttons on screen, in order (the native cyoa choice handler, or ours once hooked)
static void scan(){
    count=0;
    for(int i=0;i<*(int*)0x6ca2e0&&count<8;i++){
        auto b=btn(i);uintptr_t h=*(uintptr_t*)(b+0xe4);
        if(h!=0x4329e0&&h!=uintptr_t(&button))continue;
        int index=*(int*)(b+4);if(index<0||index>=8)continue;
        choices[count++]={index,b};
    }
}
// This PC's screen has the choices up (typed out; this PC's own pause doesn't count: it must not hold the others).
// Each PC says so in its pad (Ready), and the ballot opens at the frame every voter's pad says so: the text types out
// on each PC's own screen, at its own pace (a busy or unfocused window can be seconds late), so opening on our own
// screen's say-so let one PC count votes the others never saw (2026-12-09: a split at the run's first question).
constexpr uint32_t Ready=1u<<23;
static uint32_t ready_since;                                       // the frame the first voter was ready (0: none)
static bool typed(){return *(volatile int*)0xa61478>=*(volatile int*)0xa6147c&&!*(volatile int*)0xa61830;}
static int buttons_here(){
    int n=0;
    for(int i=0;i<*(int*)0x6ca2e0;i++){auto b=btn(i);uintptr_t h=*(uintptr_t*)(b+0xe4);if(h!=0x4329e0&&h!=uintptr_t(&button))continue;int x=*(int*)(b+4);if(x>=0&&x<8)n++;}
    return n;
}
// at our frame end, into the pad we send (also with our pause menu open)
static void ready(lockstep::Pad &mine){
    static const int slow=getenv("DRTC_TEST_SLOW_TYPE")?atoi(getenv("DRTC_TEST_SLOW_TYPE")):0; // TEST ONLY: this PC types each question this many frames late
    static int held;static bool was_typed;
    if(slow&&eventvote::modal()){
        bool t=typed();if(was_typed&&!t)held=0;was_typed=t;
        if(!t&&held<slow){held++;*(volatile int*)0xa61478=0;}
    }else held=0;
    if(eventvote::modal()&&typed()&&buttons_here())mine.buttons|=Ready;
}
// The mouse (this PC's own) in the shared run. The pointer differs per PC, so it never reaches the game: it goes into
// our pad (bits 24-29: the game button under it, 1-63; bit 30: a left click on it) and every copy applies it at the
// same frame like any other input. On a vote, hovering a choice moves this player's cursor there and a click votes
// for it (sent only while the pointer moves or clicks, so a still mouse leaves the keys and controller in charge);
// on any other game button (the game's own menus: shops, the car, the map...), a click presses it.
constexpr int MouseShift=24;constexpr uint32_t MouseBits=63u<<MouseShift,MouseClick=1u<<30;
struct Mouse {float x,y;bool in,down,click,moved;};
static Mouse ptr{-1,-1};static uint64_t moved_at; // (the last real move: our pointer shows for a while after)
// TEST ONLY: DRTC_TEST_MOUSE_VOTE=n points at choice n of each ballot and clicks it; DRTC_TEST_MOUSE_CLICK=frame:LABEL
// clicks the game button with that label at that frame (through the pad, like a real click)
static int test_mouse=-2;static uint32_t test_frames,test_click_at;static char test_click[64];
static uint8_t *btn_at(int i){return (uint8_t*)0x6ca300+0x150*i;}
static bool visible(uint8_t *b){return !b[0xbd]&&*(uint32_t*)(b+0xe4)&&*(float*)(b+0x20)>0&&*(float*)(b+0x24)>0;}
static bool over(uint8_t *b,float x,float y){
    return std::fabs(x-*(float*)(b+16)-*(float*)(b+24))<=*(float*)(b+0x20)*.5f&&std::fabs(y-*(float*)(b+20))<=*(float*)(b+0x24)*.5f;
}
// once a frame end (lsmenu::pad, first thing): where the pointer is in game pixels (the same units the buttons use)
static void sample(){
    static auto state=lockstep::sdl_fn<uint32_t(__cdecl*)(int*,int*)>("SDL_GetMouseState");
    static auto focus=lockstep::sdl_fn<void*(__cdecl*)()>("SDL_GetMouseFocus");
    if(test_mouse==-2){
        auto s=getenv("DRTC_TEST_MOUSE_VOTE");test_mouse=s?atoi(s):-1;
        if(auto c=getenv("DRTC_TEST_MOUSE_CLICK")){test_click_at=uint32_t(atoi(c));if(auto k=strchr(c,':'))snprintf(test_click,sizeof(test_click),"%s",k+1);if(test_mouse<0)test_mouse=-3;}
    }
    int x=0,y=0;uint32_t b=state?state(&x,&y):0;
    Mouse m{float(x),float(y),focus&&focus()!=nullptr,false,false,false};m.down=m.in&&(b&1);
    lockstep::to_locked(m.x,m.y); // (in lockstep the game draws a fixed-size window fitted into the real one)
    if(static const char *tp=getenv("DRTC_TEST_POINTER");tp){float x=0,y=0;sscanf(tp,"%f,%f",&x,&y);m={x,y,true,false,false,false};moved_at=GetTickCount64();} // TEST ONLY: the pointer held here, no clicks
    if(test_mouse>=0){ // TEST ONLY: hover choice n for 40 frames of an open ballot, then click it
        m={-1,-1,false,false,false,false};
        if(id&&count>1&&shown()){
            uint8_t *c=choices[std::min(test_mouse,count-1)].button;
            m.x=*(float*)(c+16)+2;m.y=*(float*)(c+20)-1;m.in=true;m.down=++test_frames%60>40;
        }else test_frames=0;
    }else if(test_mouse==-3){ // TEST ONLY: the labelled button, pressed for 6 frames from that frame
        m={-1,-1,false,false,false,false};uint32_t f=lockstep::clock_state.frame;
        if(test_click_at&&f>=test_click_at&&f<test_click_at+6)for(int i=0;i<*(int*)0x6ca2e0;i++){
            auto c=btn_at(i);const char *l=*(char**)(c+0xc8);
            if(visible(c)&&l&&!_stricmp(l,test_click)){m.x=*(float*)(c+16)+*(float*)(c+24);m.y=*(float*)(c+20);m.in=true;m.down=f>=test_click_at+2;break;}
        }
    }
    m.click=m.down&&!ptr.down;m.moved=m.x!=ptr.x||m.y!=ptr.y;ptr=m;
    if(m.in&&(m.moved||m.click))moved_at=GetTickCount64();
}
// the game button under the pointer (1-63; 0: none): a vote choice first, else the last drawn (on top)
static int under_mouse(){
    if(!ptr.in)return 0;
    int n=std::min(*(int*)0x6ca2e0,63),top=0;
    for(int i=0;i<n;i++){
        auto b=btn_at(i);if(!visible(b)||!over(b,ptr.x,ptr.y))continue;
        if(id&&position_of(b)>=0)return i+1;
        top=i+1;
    }
    return top;
}
// at our frame end, into the pad we send
static void mouse(lockstep::Pad &mine){
    if(ptr.in&&ptr.click&&!id&&eventvote::modal()&&!shown()){mine.buttons|=1u<<0;return;} // (the text still typing: a click skips it, like A)
    int at=under_mouse();if(!at)return;
    if(id&&winner<0&&count&&shown()&&position_of(btn_at(at-1))>=0){ // a vote choice: hover moves our cursor, a click is A
        if(ptr.moved||ptr.click)mine.buttons|=uint32_t(at)<<MouseShift;
        if(ptr.click)mine.buttons|=1u<<0;
    }else if(ptr.click)mine.buttons|=uint32_t(at)<<MouseShift|MouseClick;
}
// a game button's own code, not ours (our title and lobby controls act on this PC alone: never from someone's click)
static bool game_button(uint8_t *b){uint32_t h=*(uint32_t*)(b+0xe4);return h>=0x401000&&h<0x4d0000&&h!=0x47b960;}
static int dir(const lockstep::Pad &p){
    if(p.axes[1]<-16000||(p.buttons&(1u<<11)))return -1;
    if(p.axes[1]>16000||(p.buttons&(1u<<12)))return 1;
    return 0;
}
static bool pressed(const lockstep::Pad &now,const lockstep::Pad &before,uint32_t bit){return (now.buttons&bit)&&!(before.buttons&bit);}
// players with a character on the road vote (all of them if nobody has one)
static uint8_t voters(uint32_t f,int players){
    uint8_t here=0;for(int k=0;k<players;k++)if(!lsnet::gone(k,f))here|=uint8_t(1u<<k); // (not a seat without a player, nor one who left)
    uint8_t m=0;for(int k=0;k<players;k++)if(rd(0x9e20e8+4*k))m|=uint8_t(1u<<k);
    m&=here;return m?m:here;
}
static void open(uint32_t f,int players){
    id=f;first_vote=decided_at=0;winner=-1;applied=tie=false;members=voters(f,players);
    static const bool spread=getenv("DRTC_LS_VOTE_SPREAD")!=nullptr; // TEST ONLY: player k's cursor starts on choice k (ties)
    for(int k=0;k<4;k++){cursor[k]=spread?k%count:0;picks[k]=-1;}
    eventvote::load_paint();dice::clear();
    char t[120];snprintf(t,sizeof(t),"frame %u: open, %d choices, voters %x",f,count,members);log_vote(t);
}
static void close(){id=0;dice::clear();}
static void decide(uint32_t f){
    int tally[8]{};bool all=true;
    for(int k=0;k<4;k++)if(members&(1u<<k)){int p=position(picks[k]);if(p<0)all=false;else ++tally[p];}
    if(!all&&!(first_vote&&f-first_vote>=SkipAfter))return;
    int top=0;for(int i=0;i<count;i++)top=std::max(top,tally[i]);
    if(!top)return;
    unsigned tied=0;for(int i=0;i<count;i++)if(tally[i]==top)tied|=1u<<i;
    char t[160];
    if(!(tied&(tied-1))){
        for(int i=0;i<count;i++)if(tied&(1u<<i))winner=choices[i].index;
        snprintf(t,sizeof(t),"frame %u: choice %d wins (%d of the votes)",f,winner,top);
    }else{
        // the d20 roll-off: seeded from the run and the ballot, so every copy rolls the same numbers
        uint64_t s=0x9E3779B97F4A7C15ull^(uint64_t(id)<<17)^rd(0x9d6284);
        auto d20=[&s]{s^=s<<13;s^=s>>7;s^=s<<17;return int(s%20)+1;};
        uint8_t rolls[8];int at=drvote::roll_off(tied,rolls,d20);
        winner=choices[at].index;tie=true;
        drvote::Roll r{};r.id=id;r.winner=uint8_t(winner);
        for(int i=0;i<count;i++)r.rolls[choices[i].index]=rolls[i];
        dice::start(r);
        snprintf(t,sizeof(t),"frame %u: tie (%d votes each), dice roll %d %d %d %d -> choice %d",f,top,rolls[0],rolls[1],rolls[2],rolls[3],winner);
    }
    decided_at=f;log_vote(t);
}
// at the end of frame f-1, with everyone's pads for frame f: run the vote, and hide the pads from the menu while it's open
// everyone's mouse clicks on game buttons (not vote choices: those go through the vote), pressed in player order
static void clicks(uint32_t f,lockstep::Pad *in,int players){
    for(int k=0;k<players;k++){
        uint32_t m=in[k].buttons;in[k].buttons&=~(MouseBits|MouseClick);
        if(!(m&MouseClick))continue;
        int at=int((m&MouseBits)>>MouseShift);if(!at||at>*(int*)0x6ca2e0)continue;
        auto b=btn_at(at-1);uint32_t h=*(uint32_t*)(b+0xe4);
        if(!visible(b)||!game_button(b)||h==0x4329e0||h==uintptr_t(&button))continue;
        const char *l=*(char**)(b+0xc8);char t[140];snprintf(t,sizeof(t),"lockstep mouse: frame %u: player %d clicks button %d '%.40s'",f,k+1,at-1,l?l:"");log_line(t);
        ((int(__cdecl*)(void*,int))uintptr_t(h))(b,3);
    }
}
static void step(uint32_t f,lockstep::Pad *in,int players){
    uint8_t ready=0;for(int k=0;k<4;k++){if(in[k].buttons&Ready)ready|=uint8_t(1u<<k);in[k].buttons&=~Ready;} // (never a game button)
    { // (the vote reads the hover from the pads; anything else the mouse did is a click on a game button)
        lockstep::Pad keep[4];for(int k=0;k<4;k++)keep[k]=in[k];
        clicks(f,in,players);
        for(int k=0;k<players;k++)if(!(keep[k].buttons&MouseClick))in[k].buttons|=keep[k].buttons&MouseBits;
    }
    if(players<1||!eventvote::modal()){if(id)close();for(int k=0;k<4;k++)last[k]=in[k];return;} // (alone too: the one vote decides, and the mouse works the same)
    if(id&&applied){
        if(eventvote::num(0x17a0)){for(int k=0;k<4;k++){last[k]=in[k];in[k]={};}return;} // the game hasn't taken it yet
        close(); // taken: whatever page comes next gets a new vote
    }
    // a page typing out again while a ballot is open is a new page (the same question asked again): it gets a fresh vote
    if(id&&!applied&&rd(0xa61478)<rd(0xa6147c)){close();for(int k=0;k<4;k++)picks[k]=-1;log_vote("new page typing: ballot closed");}
    scan();
    if(!count){if(id)close();for(int k=0;k<4;k++)last[k]=in[k];return;}
    for(int i=0;i<count;i++)*(void**)(choices[i].button+0xe4)=(void*)button; // (ours from the start: the native pick never runs)
    static const bool own_screen=getenv("DRTC_TEST_OLD_VOTE")!=nullptr; // TEST ONLY: the old way (opens on this PC's own screen: splits)
    if(own_screen&&!id&&!shown()){for(int k=0;k<4;k++)last[k]=in[k];return;}
    if(!id&&!own_screen){
        uint8_t need=voters(f,players);
        if((ready&need)!=need){ // not up on every voter's screen yet (A still skips the text as usual)
            if(!ready){ready_since=0;for(int k=0;k<4;k++)last[k]=in[k];return;}
            if(!ready_since)ready_since=f;
            if(!typed())*(volatile int*)0xa61478=*(volatile int*)0xa6147c; // (someone's is up: ours stops typing too)
            if(f-ready_since<600){for(int k=0;k<4;k++)last[k]=in[k];return;}
            char t[120];snprintf(t,sizeof(t),"frame %u: voters %x never all ready (ready %x): opening anyway",f,need,ready);log_vote(t);
        }
        ready_since=0;open(f,players);
    }
    if(!id)open(f,players);
    if(winner<0)for(int k=0;k<players;k++)if(members&(1u<<k)){
        int d=dir(in[k]),m=in[k].buttons&MouseBits?position_of(btn_at(int((in[k].buttons&MouseBits)>>MouseShift)-1))+1:0;
        if(d&&d!=dir(last[k])&&picks[k]<0)cursor[k]=(cursor[k]+d+count)%count;
        if(m&&m<=count&&picks[k]<0)cursor[k]=m-1; // (the mouse: before A, so a click votes for what it's on)
        if(pressed(in[k],last[k],1u<<0)){
            char t[120];
            if(count==1){winner=choices[0].index;decided_at=f;snprintf(t,sizeof(t),"frame %u: player %d goes on",f,k+1);log_vote(t);break;}
            if(picks[k]<0){
                picks[k]=choices[std::min(cursor[k],count-1)].index;if(!first_vote)first_vote=f;
                eval_local("sfx{ crunch 450 filt! 0.5 q! 0.4 scale! 0.7 pitch! }");
                snprintf(t,sizeof(t),"frame %u: player %d votes %d",f,k+1,picks[k]);log_vote(t);
            }
        }
        if(pressed(in[k],last[k],1u<<1)&&picks[k]>=0){
            picks[k]=-1;char t[80];snprintf(t,sizeof(t),"frame %u: player %d takes the vote back",f,k+1);log_vote(t);
        }
    }
    if(winner<0&&count>1)decide(f);
    if(winner>=0&&!applied&&f-decided_at>=(tie?DiceFrames:count>1?MarkFrames:0)){
        auto &num=eventvote::num;
        num(0x13e8)=num(0x13ec);num(0x179c)=winner;num(0x17a4)=winner;num(0x17a0)=1;applied=true;
        char t[80];snprintf(t,sizeof(t),"frame %u: choice %d applied",f,winner);log_vote(t);
    }
    for(int k=0;k<4;k++){last[k]=in[k];in[k]={};}
}
// a choice button (event 7 draws it, event 3 is the native pick): each voter's paint tag on the choice they voted
// for, a faint one where their cursor is, and the dice on a roll-off. Drawing only: it reads the vote, never changes it.
static int button(void *ptr,int event){
    if(event==3)return 0; // (a pick is the vote's, at the same frame on every PC)
    int result=FN(0x4329e0,int,void*,int)(ptr,event);
    if(event!=7||!id||!shown()||count<2)return result; // (one button: no vote to show)
    auto b=static_cast<uint8_t*>(ptr);int choice=*(int*)(b+4);
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    if(dice::roll.id==id&&choice>=0&&choice<8&&dice::roll.rolls[choice]){
        dice::solid=eventvote::particles+63;dice::draw(choice,*(float*)(b+16),*(float*)(b+20),*(float*)0x4d14ac);
    }
    float height=*(float*)(b+0x24),width=*(float*)(b+0x20),border=4.f*(*(float*)0x4d14ac);
    float pixel=std::min({height*.44f/14.f,width*.075f/14.f,(height-2*border)/(paint::height+4)});
    if(pixel>0){
        float gap=std::max(1.f,std::round(2*pixel)),y=*(float*)(b+20);
        float right=std::round(*(float*)(b+16)+width*.5f-border)+1.f-gap;
        for(int k=3;k>=0;k--){
            if(!(members&(1u<<k)))continue;
            bool voted=picks[k]==choice,hover=picks[k]<0&&winner<0&&count&&choices[std::min(cursor[k],count-1)].index==choice;
            if(!voted&&!hover)continue;
            const auto &ink=paint::extents[k];
            float dest=right-(ink.right-paint::width*.5f)*pixel;right-=(ink.right-ink.left)*pixel+gap;
            paint::tag(eventvote::particles+63,k,dest,y,pixel,uint64_t(k+1)*1000003u+uint64_t(id)*7919u+uint64_t(choice)*31u,voted?1.f:.35f);
        }
    }
    memcpy((void*)0x4d10c0,saved,sizeof(saved));
    return result;
}
}
static void ls_vote_step(uint32_t f,lockstep::Pad *in,int players){lsvote::step(f,in,players);}
static void ls_vote_reset(){lsvote::reset();}
