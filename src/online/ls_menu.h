// The private pause menu in lockstep (included by online.cpp after ls_vote.h). The game's own pause would stop the
// shared run on every copy, so Start (Esc/P) never goes into the shared game: it opens this overlay on our screen
// only. The run keeps going for everyone (our survivor stands still: our pad is neutral while it's open). It is
// drawn at the end of the game's own render pass (run_ui.h) and reads only our own controls, so nothing in it touches the simulation.
// RESUME closes it; LEAVE THE RUN (press twice) tells everyone, who free our survivor at the same frame, and takes
// us back to the title.
namespace lsmenu {
namespace dice=eventvote::dice;
static const bool bot=getenv("DRTC_LS_BOT")!=nullptr; // the test bots press Start at random: no menu for them
static bool open,confirm;static int sel;static lockstep::Pad last;
static const char *items[2]={"RESUME","LEAVE THE RUN"};
static uint32_t test_open,test_leave; // TEST ONLY: DRTC_LS_TEST_PAUSE=frame (open, close 300 frames later), DRTC_LS_TEST_LEAVE=frame

static void text(const char *s,float cx,float y,float scale,float r,float g,float b,float a){
    mission::set_position(0,0,scale); // (the width uses the turtle's scale, which a box changes)
    float width=FN(0x4039f0,float,void*,const char*)((void*)0xa3fb04,s);
    mission::set_position(std::round(cx-width*.5f),y,scale);
    FN(0x409d20,void,float,float,float,float)(r,g,b,a);
    FN(0x474b80,void,const char*,int)(s,0);
}
static uint32_t drawn; // the frame drawn last (once a frame, whichever render pass comes first)
static void draw(){
    if(drawn==lockstep::clock_state.frame)return;drawn=lockstep::clock_state.frame;
    eventvote::load_paint();dice::solid=eventvote::particles+63;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)(),u=*(float*)0x4d14ac;
    dice::rect(0,0,w,h,0,0,0,.45f);
    const float pw=150*u,ph=70*u,px=std::round(w*.5f-pw*.5f),py=std::round(h*.5f-ph*.5f);
    dice::rect(px-u,py-u,pw+2*u,ph+2*u,.85f,.8f,.7f,1);
    dice::rect(px,py,pw,ph,.08f,.07f,.07f,.95f);
    const float cx=w*.5f;
    text("PAUSED",cx,py+6*u,u,1,.85f,.3f,1);
    text("(just you: the run goes on)",cx,py+17*u,u,.6f,.6f,.6f,1);
    for(int i=0;i<2;i++){
        const char *s=i==1&&confirm?"PRESS AGAIN TO LEAVE":items[i];
        bool on=sel==i;float y=py+(33+i*14)*u;
        if(on)dice::rect(px+8*u,y-2*u,pw-16*u,12*u,i==1&&confirm?.45f:.25f,.12f,.1f,1);
        text(s,cx,y,u,on?1.f:.65f,on?1.f:.65f,on?1.f:.65f,1);
    }
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
static bool pressed(const lockstep::Pad &now,uint32_t bit){return (now.buttons&bit)&&!(last.buttons&bit);}
static int dir(const lockstep::Pad &p){return p.axes[1]<-16000||(p.buttons&(1u<<11))?-1:p.axes[1]>16000||(p.buttons&(1u<<12))?1:0;}
// each frame end in the shared run, with our own pad: returns 1 to leave the run; the pad the game gets is neutral
// while the menu is open, and never has Start
static int pad(lockstep::Pad &mine,uint32_t f){
    static bool once;if(!once){once=true;
        if(auto s=getenv("DRTC_LS_TEST_PAUSE"))test_open=uint32_t(atoi(s));
        if(auto s=getenv("DRTC_LS_TEST_LEAVE"))test_leave=uint32_t(atoi(s));}
    lockstep::Pad now=mine;mine.buttons&=~(1u<<6);
    int result=0;
    if(test_open&&f==test_open){open=true;sel=0;confirm=false;{char t[96];snprintf(t,sizeof(t),"lockstep menu: open (test), state %x",((int(__cdecl*)())uintptr_t(0x4069e0))());log_line(t);}}
    if(test_open&&f==test_open+300&&open){open=false;log_line("lockstep menu: closed (test)");}
    if(test_leave&&f==test_leave)result=1;
    if(!open){
        if(!bot&&pressed(now,1u<<6)){open=true;sel=0;confirm=false;now.buttons|=1u<<0;} // (A held from Start doesn't pick)
    }else if(!bot){
        int d=dir(now);if(d&&d!=dir(last)){sel=(sel+d+2)%2;confirm=false;}
        if(pressed(now,1u<<6)||pressed(now,1u<<1))open=false;
        else if(pressed(now,1u<<0)||pressed(now,1u<<2)){
            if(sel==0)open=false;
            else if(confirm)result=1;
            else confirm=true;
        }
    }
    last=now;
    if(open||result)mine={};
    if(result)open=false;
    ls_overlay=open?draw:nullptr;
    return result;
}
}
static int ls_menu_pad(lockstep::Pad &mine,uint32_t f){return lsmenu::pad(mine,f);}
