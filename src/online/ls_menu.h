// The private pause menu in lockstep (included by online.cpp after ls_vote.h). The game's own pause would stop the
// shared run on every copy, so Start (Esc/P) never goes into the shared game: it opens this overlay on our screen
// only. The run keeps going for everyone (our survivor stands still: our pad is neutral while it's open). It is
// drawn at the end of the game's own render pass (run_ui.h) and reads only our own controls, so nothing in it touches the simulation.
// RESUME closes it; INVITE FRIENDS (the host) opens Steam's invite dialog over the run, and a friend who joins comes in
// at the run's next stop on the road; LEAVE THE RUN (press twice) tells everyone, who free our survivor at the same
// frame, and takes us back to the title.
namespace lsmenu {
namespace dice=eventvote::dice;
static const bool bot=getenv("DRTC_LS_BOT")!=nullptr; // the test bots press Start at random: no menu for them
static bool open,confirm;static int sel;static lockstep::Pad last;
static int count(){return hosting&&lobby_id?3:2;} // (the host's menu has INVITE FRIENDS)
static const char *item(int i){return i==0?"RESUME":i==count()-1?"LEAVE THE RUN":"INVITE FRIENDS";}
static bool leave_row(int i){return i==count()-1;}
// the host's INVITE FRIENDS: Steam's invite dialog over the run (the host's friends it lists may join the lobby);
// with the overlay off, our friend code on the clipboard instead
static void invite(){
    if(!hosting||!lobby_id)return;
    if(p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog&&p_SteamAPI_ISteamUtils_IsOverlayEnabled&&p_SteamAPI_ISteamUtils_IsOverlayEnabled(utils)){
        steam_dialog_lobby=lobby_id;p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(friends_api,lobby_id);
        log_line("lockstep menu: Steam invite dialog opened");
    }else if(invite_code::copy(false))lsnet::notice("FRIEND CODE COPIED - YOUR FRIEND PICKS JOIN WITH FRIEND CODE");
    else lsnet::notice("COULDN'T COPY THE FRIEND CODE");
}
static uint32_t test_open,test_leave; // TEST ONLY: DRTC_LS_TEST_PAUSE=frame (open, close 300 frames later), DRTC_LS_TEST_LEAVE=frame

// the width text takes on screen: the game's _glyphs_w adds up the font's advances, but the glyph plotter in this
// runtime (Moki's, .drmod) draws about 8/9 of that (measured: 0.885-0.893 over three lines, two sizes)
static float text_width(const char *s,float scale){
    mission::set_position(0,0,scale); // (the width uses the turtle's scale, which a box changes)
    return FN(0x4039f0,float,void*,const char*)((void*)0xa3fb04,s)*(8.f/9.f);
}
static void text(const char *s,float cx,float y,float scale,float r,float g,float b,float a){
    float width=text_width(s,scale);
    mission::set_position(std::round(cx-width*.5f),y,scale);
    FN(0x409d20,void,float,float,float,float)(r,g,b,a);
    FN(0x474b80,void,const char*,int)(s,0);
}
// text on a dark pill of its own size: readable over any of the title's backdrops (day sky, snow, night)
static void backed(const char *s,float cx,float y,float scale,float r,float g,float b,float a){
    // (the text's middle is at y: it stands about 3.5u*k above and below)
    const float tw=text_width(s,scale),u=*(float*)0x4d14ac,k=scale/u,half=3.5f*u*k+2*u;
    eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
    dice::rect(std::round(cx-tw*.5f-5*u),std::round(y-half),std::round(tw+10*u),std::round(2*half),0,0,0,.6f);
    text(s,cx,y,scale,r,g,b,a);
}
static uint32_t drawn; // the frame drawn last (once a frame, whichever render pass comes first)
static void draw(){
    if(drawn==lockstep::clock_state.frame)return;drawn=lockstep::clock_state.frame;
    eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)(),u=*(float*)0x4d14ac;
    dice::rect(0,0,w,h,0,0,0,.45f);
    const int n=count();
    const float pw=150*u,ph=(32+14*n)*u,px=std::round(w*.5f-pw*.5f),py=std::round(h*.5f-ph*.5f);
    dice::rect(px-u,py-u,pw+2*u,ph+2*u,.85f,.8f,.7f,1);
    dice::rect(px,py,pw,ph,.08f,.07f,.07f,.95f);
    const float cx=w*.5f;
    // (text is drawn with its middle at y)
    text("PAUSED",cx,py+9*u,u,1,.85f,.3f,1);
    text("(just you - the run goes on)",cx,py+20*u,u,.6f,.6f,.6f,1);
    for(int i=0;i<n;i++){
        const char *s=leave_row(i)&&confirm?"PRESS AGAIN TO LEAVE":item(i);
        bool on=sel==i;float y=py+(36+i*14)*u;
        if(on)dice::rect(px+8*u,y-6*u,pw-16*u,12*u,leave_row(i)&&confirm?.45f:.25f,.12f,.1f,1);
        text(s,cx,y,u,on?1.f:.65f,on?1.f:.65f,on?1.f:.65f,1);
    }
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
// the row under the mouse (our own pointer: this menu is ours alone), -1 for none; the same boxes draw() uses
static int row_at_mouse(){
    const auto &m=lsvote::ptr;if(!m.in)return -1;
    const float w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)(),u=*(float*)0x4d14ac;
    const int n=count();
    const float pw=150*u,ph=(32+14*n)*u,px=std::round(w*.5f-pw*.5f),py=std::round(h*.5f-ph*.5f);
    for(int i=0;i<n;i++){float y=py+(36+i*14)*u;if(m.x>=px+8*u&&m.x<px+pw-8*u&&m.y>=y-6*u&&m.y<y+6*u)return i;}
    return -1;
}
static bool pressed(const lockstep::Pad &now,uint32_t bit){return (now.buttons&bit)&&!(last.buttons&bit);}
static int dir(const lockstep::Pad &p){return p.axes[1]<-16000||(p.buttons&(1u<<11))?-1:p.axes[1]>16000||(p.buttons&(1u<<12))?1:0;}
// each frame end in the shared run, with our own pad: returns 1 to leave the run; the pad the game gets is neutral
// while the menu is open, and never has Start
static int pad(lockstep::Pad &mine,uint32_t f){
    static bool once;if(!once){once=true;
        if(auto s=getenv("DRTC_LS_TEST_PAUSE"))test_open=uint32_t(atoi(s));
        if(auto s=getenv("DRTC_LS_TEST_LEAVE"))test_leave=uint32_t(atoi(s));}
    lsvote::sample();
    lockstep::Pad now=mine;mine.buttons&=~(1u<<6);
    int result=0;
    if(test_open&&f==test_open){open=true;sel=0;confirm=false;{char t[96];snprintf(t,sizeof(t),"lockstep menu: open (test), state %x",((int(__cdecl*)())uintptr_t(0x4069e0))());log_line(t);}}
    if(test_open&&f==test_open+300&&open){open=false;log_line("lockstep menu: closed (test)");}
    if(test_leave&&f==test_leave)result=1;
    if(!open){
        if(!bot&&pressed(now,1u<<6)){open=true;sel=0;confirm=false;now.buttons|=1u<<0;} // (A held from Start doesn't pick)
    }else if(!bot){
        const int n=count();if(sel>=n)sel=n-1;
        int d=dir(now);if(d&&d!=dir(last)){sel=(sel+d+n)%n;confirm=false;}
        int row=row_at_mouse();bool click=row>=0&&lsvote::ptr.click;
        if(row>=0&&row!=sel&&(lsvote::ptr.moved||click)){sel=row;confirm=false;}
        if(pressed(now,1u<<6)||pressed(now,1u<<1))open=false;
        else if(pressed(now,1u<<0)||pressed(now,1u<<2)||click){
            if(sel==0)open=false;
            else if(!leave_row(sel)){open=false;invite();}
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
// The pointer in the shared run: the game hides the system one and draws its own from mouse events, which lockstep
// keeps from it (they differ per PC), so ours is drawn here, on this screen only, for 3 s after the mouse moves.
// SPECTATING (drawing only, this PC): shown at the top while this player has no survivor and someone else still has
// one (theirs died and no free teammate was left to take over). Only on the walking screen: votes and menus are left clear.
// Safe at an exit (ls_safe.h): SAFE (or IN THE CAR) with how to go back in; everyone sees the leaving countdown.
namespace lsspectate {
static bool spectating(){
    using namespace lsnet;
    if(!active||over||players<2||me<0||me>=players||left_at[me]||state()!=0x4d1400)return false;
    if(seat_slot(me))return false;
    for(int k=0;k<players&&k<4;k++)if(k!=me&&!left_at[k]&&seat_slot(k))return true;
    return false;
}
static void draw(){
    // (held for half a second first: at the start of a room a seat is empty for a frame before its survivor is set)
    static uint32_t since=UINT32_MAX;static bool was;const uint32_t f=lockstep::clock_state.frame;
    if(!spectating())since=UINT32_MAX;else if(since==UINT32_MAX||since>f)since=f;
    bool now=since!=UINT32_MAX&&f-since>=30;
    if(now!=was){was=now;char t[80];snprintf(t,sizeof(t),"lockstep: frame %u: %s",lockstep::clock_state.frame,now?"spectating":"not spectating");log_line(t);}
    const int kind=lsnet::active&&!lsnet::over&&lsnet::me>=0&&state()==0x4d1400?ls_safe_kind(lsnet::me):0,left=state()==0x4d1400?ls_safe_left():-1;
    const bool toast=lsnet::active&&!lsnet::over&&GetTickCount64()<lsnet::toast_until;
    if(!now&&!kind&&left<0&&!toast)return;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),u=*(float*)0x4d14ac;
    if(now)lsmenu::text("SPECTATING",w*.5f,16*u,u,1,1,1,.9f);
    else if(kind==4){ // driving (ls_safe.h): the game's car menu is at the bottom; who'd be left behind
        lsmenu::text("YOU'RE DRIVING",w*.5f,16*u,u,.55f,1,.55f,.95f);
        const int out=ls_safe_out();int n=0,first=-1;for(int k=0;k<4;k++)if(out&(1<<k)){if(first<0)first=k;n++;}
        char s[64];if(!n)snprintf(s,sizeof(s),"EVERYONE'S IN");else if(n==1)snprintf(s,sizeof(s),"PLAYER %d IS STILL OUT",first+1);else snprintf(s,sizeof(s),"%d PLAYERS ARE STILL OUT",n);
        lsmenu::text(s,w*.5f,30*u,u*.7f,1,1,1,.8f);
    }
    else if(kind){
        lsmenu::text(kind==3?"IN THE CAR - SPECTATING":"SAFE - SPECTATING",w*.5f,16*u,u,.55f,1,.55f,.95f);
        lsmenu::text(kind==3?"PRESS USE TO GET OUT":"PRESS USE TO GO BACK IN",w*.5f,30*u,u*.7f,1,1,1,.8f);
    }
    if(left>=0){char s[48];snprintf(s,sizeof(s),"EVERYONE'S OUT - LEAVING IN %d",(left+59)/60);lsmenu::text(s,w*.5f,(kind||now?44:16)*u,u,1,.85f,.3f,.95f);}
    if(toast)lsmenu::backed(lsnet::toast,w*.5f,(left>=0?58:kind||now?44:16)*u,u*.8f,1,.6f,.45f,.95f);
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
}
namespace lspointer {
// The game keeps the mouse at 0x9525a0/a4 (_mouse_state: window pixels, ints) and 0x86c850/54 (_mouse: its own units),
// from mouse events, which lockstep keeps from it (they differ per PC). Its hover test (_main_is_cursor_hover 0x478f80,
// called by the buttons' draw) and its hand (_cursor_draw 0x431b60, sprite _cursor_spriteid) use the mouse only while
// _cursor_timeout (0x4d1340) runs: a mouse move sets it to 60 frames, the update counts it down, a stick move zeroes it.
// While this PC's screen draws, all three hold this PC's own pointer (the timer running for 3 s after it moved), so the
// highlight and the hand follow our mouse on our screen only; the shared values go back before the next frame, so the
// simulation never sees ours. Clicks still go through the pads (ls_vote.h).
constexpr uintptr_t CursorTimeout=0x4d1340;
static int32_t keep_i[2],keep_timeout;static float keep_f[2];static bool lent;static uint64_t pad_at; // pad_at: our keys/controller last used
static void lend(){
    if(lent||!lockstep::clock_state.active||lsnet::over)return;
    const auto &m=lsvote::ptr;
    auto pi=(int32_t*)0x9525a0;auto pf=(float*)0x86c850;
    memcpy(keep_i,pi,8);memcpy(keep_f,pf,8);keep_timeout=*(int32_t*)CursorTimeout;lent=true;
    const bool use=m.in&&lsvote::moved_at>=pad_at&&GetTickCount64()-lsvote::moved_at<10000; // (the mouse is what we use now)
    *(int32_t*)CursorTimeout=use?60:0; // (0: the game's own cursors, moved by the pads, show the selection)
    if(!m.in)return;
    static float ratio;if(!ratio){ratio=keep_f[0]>1&&keep_i[0]>1?float(keep_i[0])/keep_f[0]:*(float*)0x4d14ac;if(!(ratio>.1f&&ratio<16))ratio=2;}
    pi[0]=int32_t(m.x);pi[1]=int32_t(m.y);pf[0]=m.x/ratio;pf[1]=m.y/ratio;
}
static void give_back(){ // (at the frame's end, after everything drew: the game's own hand draws after the screens)
    if(!lent)return;lent=false;
    memcpy((void*)0x9525a0,keep_i,8);memcpy((void*)0x86c850,keep_f,8);*(int32_t*)CursorTimeout=keep_timeout;
}
static void draw(){
    static const bool arrow=getenv("DRTC_LS_OWN_ARROW")!=nullptr; // (the old extra arrow: on a real screen the game's hand is the system cursor, already at the mouse)
    if(!arrow)return;
    const auto &m=lsvote::ptr;
    if(!lockstep::clock_state.active||lsnet::over||!m.in||GetTickCount64()-lsvote::moved_at>3000)return;
    eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float p=std::max(1.f,std::round(*(float*)0x4d14ac)),x=std::round(m.x),y=std::round(m.y);
    // an arrow, 11 pixels tall: black edge, white inside
    static const uint8_t rows[11]={1,2,3,4,5,6,7,8,5,2,1};
    for(int r=0;r<11;r++){
        float wide=rows[r]+1.f;
        eventvote::dice::rect(x-p,y+(r-1)*p,(wide+1)*p,3*p,0,0,0,1);
    }
    for(int r=1;r<10;r++){
        float wide=r<8?float(rows[r]-1):r==8?2.f:1.f;if(wide<1)continue;
        eventvote::dice::rect(x,y+r*p,wide*p,p,1,1,1,1);
    }
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
}
// the mouse over a vote choice (not while our pause menu covers it; the test bots only with the TEST ONLY switch)
static void ls_vote_mouse(lockstep::Pad &mine,bool bot){
    // (the keys or a controller used after the mouse: the game's own cursors show the selection again, as when a stick
    // moves in the game; ls_menu.h lspointer::lend)
    bool pad_used=(mine.buttons&0x1fffffu)!=0;for(int a=0;a<4;a++)if(std::abs(int(mine.axes[a]))>8000)pad_used=true;
    if(pad_used&&!bot&&!getenv("DRTC_TEST_POINTER"))lspointer::pad_at=GetTickCount64();
    lsvote::ready(mine);if(!lsmenu::open&&(!bot||lsvote::test_mouse!=-1))lsvote::mouse(mine);}
static void ls_menu_reset(){lsmenu::open=lsmenu::confirm=false;lsmenu::last={};}
// Player rings (lockstep, drawing only): a faint ring in the player's vote colour (gold, magenta, cyan, green) at the
// feet of each player's survivor, so everyone can tell who is who while walking. Drawn just before the room's things
// (a patched call in _base_render), with the same placement the game uses for each thing (_turtle_trans from the
// thing's position minus the camera), so the rings sit under the survivors.
namespace lsrings {
// how lit each player's spot is (0 dark .. 1 lit), read back from the finished frame (sample): a ring fades out in the
// dark, so it never shows where someone is that the game itself hides
static float light[4]={1,1,1,1};static float spot[4][2];static bool have_spot[4];static float px_scale=2;
static void draw(){
    if(!lsnet::active||lsnet::over||lsnet::players<2)return;
    eventvote::load_paint();const int solid=eventvote::particles+63;
    uint8_t base[96];memcpy(base,(void*)0x4d10c0,sizeof(base));
    const double sx=*(double*)0x4d10d8,sy=*(double*)0x4d10e0;
    const float cx=*(float*)0xa10340,cy=*(float*)0xa10344;const uint8_t room=*(uint8_t*)0x9d6294;
    for(int k=0;k<lsnet::players&&k<4;k++){
        have_spot[k]=false;
        if(lsnet::left_at[k])continue;
        auto t=*(uint8_t**)uintptr_t(0x9e20e8+4*k);if(!t||t[4]!=room||ls_safe_kind(k))continue; // (safe: hidden, no ring)
        float x,y;memcpy(&x,t+0x2c,4);memcpy(&y,t+0x30,4);
        // where the feet are on screen (the turtle's first two fields are window pixels, from the top left)
        memcpy((void*)0x4d10c0,base,sizeof(base));
        FN(0x409f10,void,double,double)(double(x-cx),double(-(y-cy)));
        const double *td=(const double*)0x4d10c0;spot[k][0]=float(td[0]);spot[k][1]=float(td[1]);px_scale=float(td[3]>0?td[3]:2);have_spot[k]=true;
        static const bool test_dots=getenv("DRTC_TEST_RING_LOG")!=nullptr; // TEST ONLY: show the light samples, log the light
        if(test_dots){
            static const float offs[4][2]={{-16,4},{16,4},{-12,-14},{12,-14}};
            for(auto &o:offs){memcpy((void*)0x4d10c0,base,sizeof(base));FN(0x409f10,void,double,double)(double(x-cx+o[0]),double(-(y-cy)-o[1]));
                FN(0x409c60,void,double)(0.);FN(0x409d00,void,double)(sx/32.);FN(0x409d10,void,double)(sy/32.);
                FN(0x409d20,void,float,float,float,float)(1,1,1,1);mission::draw_sprite(solid,0);}
            if(lockstep::clock_state.frame%60==0){char m[96];snprintf(m,sizeof(m),"ring test: frame %u player %d light %.2f",lockstep::clock_state.frame,k+1,light[k]);log_line(m);}
        }
        const float alpha=.55f*light[k];if(alpha<.02f)continue;
        const float *c=eventvote::paint::inks[k];
        // a pixel ellipse 20 x 8 game pixels, centred on the feet (the thing's position is 4 pixels above them)
        for(int i=0;i<40;i++){
            float a=float(i)*6.2831853f/40.f,ox=std::round(std::cos(a)*10.f),oy=std::round(std::sin(a)*4.f);
            memcpy((void*)0x4d10c0,base,sizeof(base));
            FN(0x409f10,void,double,double)(double(x-cx+ox),double(-(y-cy+oy+4.f)));
            FN(0x409c60,void,double)(0.);FN(0x409d00,void,double)(sx/16.);FN(0x409d10,void,double)(sy/16.);
            FN(0x409d20,void,float,float,float,float)(c[0],c[1],c[2],alpha);
            mission::draw_sprite(solid,0);
        }
    }
    memcpy((void*)0x4d10c0,base,sizeof(base));
}
// after the room is drawn (lighting and all), before anything goes on top: how bright the ground beside each player
// is (left, right, and behind them; not the ring itself), eased over a few frames
static void sample(){
    if(!lsnet::active||lsnet::over||lsnet::players<2)return;
    GLint vp[4];glGetIntegerv(GL_VIEWPORT,vp);
    const float u=px_scale,offs[4][2]={{-16,4},{16,4},{-12,-14},{12,-14}};
    for(int k=0;k<lsnet::players&&k<4;k++){
        if(!have_spot[k])continue;
        float best=0;
        for(auto &o:offs){
            int x=int(spot[k][0]+o[0]*u),y=int(spot[k][1]+o[1]*u);
            if(x<0||y<0||x>=vp[2]||y>=vp[3])continue;
            uint8_t px[4]={};glReadPixels(vp[0]+x,vp[1]+vp[3]-1-y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
            float v=float(std::max(px[0],std::max(px[1],px[2])))/255.f;if(v>best)best=v;
        }
        const float target=std::clamp((best-.07f)/.18f,0.f,1.f);
        light[k]+=(target-light[k])*.15f;
    }
}
static void __cdecl draw_things(){draw();FN(0x44b030,void,void)();}
static void install(){ // _base_render's call of _game_draw_things
    static bool done;if(done)return;done=true;
    uint8_t *site=(uint8_t*)uintptr_t(0x44be9b);int32_t rel;memcpy(&rel,site+1,4);
    if(site[0]!=0xE8||0x44be9b+5+rel!=0x44b030){log_line("lockstep rings: draw call not found");return;}
    DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return;
    rel=int32_t(uint32_t(uintptr_t(&draw_things))-(0x44be9b+5));memcpy(site+1,&rel,4);
    VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
    log_line("lockstep rings: in");
}
}
static void ls_rings_install(){lsrings::install();}
// The lobby before a shared run (ls_net.h lobby_tick): one line in the middle of the title for everyone: what we're waiting for, or the countdown.
// While this copy waits for someone's pads (ls_net.h frame_end), after a second: this frame dimmed, who we're waiting
// for, shown at once (the frame then isn't shown again). k: the seat, -1 unknown.
static void ls_wait_draw_impl(int k){
    if(!lockstep::game_window)return;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
    const float w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)(),u=*(float*)0x4d14ac;
    eventvote::dice::rect(0,0,w,h,0,0,0,.55f);
    char s[64];if(k>=0)snprintf(s,sizeof(s),"WAITING FOR PLAYER %d...",k+1);else snprintf(s,sizeof(s),"WAITING FOR THE OTHERS...");
    lsmenu::text(s,w*.5f,h*.5f-10*u,u*1.5f,1,.85f,.3f,1);
    lsmenu::text(k==0||!hosting?"(the host's connection is slow or lost)":"(their connection is slow or lost - if it doesn't come back, the run goes on without them)",w*.5f,h*.5f+8*u,u*.7f,1,1,1,.85f);
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
    lockstep::real_swap_window(lockstep::game_window);lockstep::skip_next_swap=true;
    char t[80];snprintf(t,sizeof(t),"lockstep net: frame %u: showing \"waiting for player %d\"",lockstep::clock_state.frame,k+1);log_line(t);
}
static bool ls_wait_draw_set=(lsnet::ls_wait_draw=ls_wait_draw_impl,true);
// why the last run ended early (lsnet::left_note), on the title for a while after it
static uint64_t note_until;
static void ls_note_draw(){
    if(!at_title()||!lsnet::left_note||GetTickCount64()>note_until)return;
    {static const char *logged;if(logged!=lsnet::left_note){logged=lsnet::left_note;char t[160];snprintf(t,sizeof(t),"lockstep: on the title: %s",logged);log_line(t);}}
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),u=*(float*)0x4d14ac;
    eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
    eventvote::dice::rect(0,6*u,w,16*u,0,0,0,.6f);
    lsmenu::text(lsnet::left_note,w*.5f,14*u,u,1,.55f,.45f,1); // (the band's middle: text is centred on y)
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
static void ls_lobby_draw(){
    if(!at_title())return;
    ls_note_draw();
    // (the ready mark is the seat's paint tag on its card: party_game.h card)
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)(),u=*(float*)0x4d14ac;
    const uint8_t mask=lsnet::ready_mask;
    char line[96];float r=1,g=1,bl=1,scale=u;
    const int me=hosting?0:lsnet::my_seat();
    int n=1,ready=mask&1;for(int k=1;k<4;k++)if(seats[k].id){n++;if(mask&(1u<<k))ready++;} // (the players; bots are always ready)
    const bool mine=me>=0&&(mask&(1u<<me));
    if(lsnet::regrouping){ // (ls_net.h regroup: the run stopped at a road save to let someone in; it loads again in a moment)
        eventvote::load_paint();eventvote::dice::solid=eventvote::particles+63;
        eventvote::dice::rect(0,0,w,h,0,0,0,.9f);
        lsmenu::text("SOMEONE IS JOINING THE RUN",w*.5f,h*.5f-12*u,u*1.5f,1,.85f,.3f,1);
        lsmenu::text("PICKING IT BACK UP FROM THE ROAD - ONE MOMENT",w*.5f,h*.5f+6*u,u*.8f,1,1,1,.85f);
        memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();return;
    }
    if(!hosting&&ls_reconnect_from){
        lsmenu::backed("RECONNECTING TO THE HOST...",w*.5f,h*.36f,u,1,.85f,.3f,1);
        memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();return;
    }
    if(!hosting&&lsnet::host_in_run){ // (we came in while the others are on a run)
        lsmenu::backed("THE RUN IS ALREADY ON - YOU JOIN AT ITS NEXT STOP ON THE ROAD",w*.5f,h*.36f,u,1,.85f,.3f,1);
        lsmenu::backed("(stay here - it starts by itself)",w*.5f,h*.36f+14*u,u*.8f,.7f,.7f,.7f,1);
        memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();return;
    }
    if(lsnet::count_left){snprintf(line,sizeof(line),"STARTING IN %u",lsnet::count_left);r=1;g=.85f;bl=.3f;scale=u*2;}
    else if(lsnet::mode<0)snprintf(line,sizeof(line),hosting?"PICK GAME MODE, THEN READY UP":lsnet::host_choosing?"THE HOST IS PICKING THE GAME MODE":"WAITING FOR THE HOST TO PICK THE GAME MODE");
    else if(!mine)snprintf(line,sizeof(line),"READY %d/%d  -  PRESS READY UP WHEN YOU'RE SET",ready,n);
    else snprintf(line,sizeof(line),"READY %d/%d  -  WAITING FOR EVERYONE  (READY UP AGAIN: NOT READY)",ready,n);
    lsmenu::backed(line,w*.5f,h*.36f,scale,r,g,bl,1);
    if(lsnet::mode>=0&&!(!hosting&&lsnet::host_choosing)){char m[64];snprintf(m,sizeof(m),"MODE: %s",lsnet::mode_titles[lsnet::mode]);lsmenu::backed(m,w*.5f,h*.36f+(lsnet::count_left?22:14)*u,u,.55f,.9f,1,1);}
    else if(lsnet::mode>=0)lsmenu::backed("THE HOST IS PICKING THE GAME MODE",w*.5f,h*.36f+14*u,u,.7f,.7f,.7f,1);
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
static void ls_pointer_restore(){lspointer::give_back();}
static void ls_note_overlay(){ls_note_draw();}
static void ls_note_from_now(){note_until=GetTickCount64()+30000;}
