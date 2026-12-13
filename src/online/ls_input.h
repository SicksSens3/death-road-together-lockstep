// Lockstep: the controls. Included by online.cpp after ls_net.h.
//
// The game turns input into commands with its bindings table (the options' CONTROLS page): 0xa103d0 + player*0x1b4,
// 13 commands of 32 bytes (two bindings {mode, key}: mode 0 = a key (the game's own key ids, below 0x69; Moki's
// runtime adds 256+ for mouse buttons and 512+ for the wheel), else a controller button), then the player's
// controller index (+0x1a0), a flag (+0x1a4), +0x1ac and the stick deadzone (+0x1b0). The table is part of the
// options file (settings_v5.data, the image of 0xa10380), so it is each PC's own. In a shared run the fake
// controllers (lockstep.h) drive every player on every PC through it: a PC with other bindings or another deadzone
// turned the same pads into other commands and the games split.
// So from the sync on, every copy's table is the game's own defaults (_main_controls_setup_default_mappings), the
// same everywhere, and each player's pad is made on their own PC from THEIR bindings: each command they press (with
// their keys, their mouse buttons or their controller's buttons) goes into the pad as the default controller button
// for that command. Sticks and the buttons their bindings don't use pass through as they are. When the run is over
// the player's own table goes back; the options save writes their own table, never the run's.
namespace lsnet{static bool run_fast_text;static bool own_fast_text();} // (the Fast Text the run uses: ls_net.h)
namespace lsinput {
constexpr uintptr_t Table=0xa103d0;constexpr unsigned Stride=0x1b4,Cmds=13,Bytes=4*Stride;
struct Bind{int32_t mode,key;};
static uint8_t own[Bytes],run[Bytes];static uint32_t own_a4;static bool swapped;
constexpr uintptr_t FastText=0xa10398; // _settings+0x18 (the options' Fast Text): the host's in a run, see lsnet::run_fast_text
static int32_t own_fast;
// TEST ONLY: DRTC_TEST_FAST_TEXT=0|1: this PC's options say so (the host's goes out in GO); DRTC_TEST_FAST_TEXT_OWN=1:
// the old way, each PC types at its own setting in the run
static void test_fast(){if(const char *f=getenv("DRTC_TEST_FAST_TEXT"))*(volatile int32_t*)FastText=atoi(f)?1:0;}
static const Bind &bind(const uint8_t *t,int p,int c,int s){return *(const Bind*)(t+p*Stride+c*32+s*8);}
static void dump(const char *what,const uint8_t *t){
    for(int p=0;p<4;p++){
        char m[600];int n=snprintf(m,sizeof(m),"lockstep input: %s P%d:",what,p+1);
        for(int c=0;c<int(Cmds)&&n<560;c++){const Bind &a=bind(t,p,c,0),&b=bind(t,p,c,1);n+=snprintf(m+n,sizeof(m)-n," %d=%s%d/%s%d",c,a.mode?"j":"k",a.key,b.mode?"j":"k",b.key);}
        const int32_t *x=(const int32_t*)(t+p*Stride+0x1a0);
        snprintf(m+n,sizeof(m)-n," | joy %d %d %d %d %d",x[0],x[1],x[2],x[3],x[4]);log_line(m);
        if(p&&!getenv("DRTC_TEST_BINDS"))break; // (the other players' rows: test runs only)
    }
}
// at the sync (start_clock), every copy at the same point
static void enter(){
    if(swapped)return;
    if(const char *t=getenv("DRTC_TEST_BINDS_SET")){ // TEST ONLY: "cmd,slot,mode,key/..." (player 1's row) and "dz=n": as if this PC's options had them
        for(const char *q=t;*q;){int c,sl,mo,k,dz;
            if(sscanf(q,"dz=%d",&dz)==1)*(int32_t*)(Table+0x1b0)=dz;
            else if(sscanf(q,"%d,%d,%d,%d",&c,&sl,&mo,&k)==4&&c>=0&&c<int(Cmds)&&sl>=0&&sl<2)*(Bind*)(Table+c*32+sl*8)=Bind{mo,k};
            const char *e=strchr(q,'/');if(!e)break;q=e+1;}
    }
    memcpy(own,(void*)Table,Bytes);own_a4=*(volatile uint32_t*)0xa103a4;
    if(!getenv("DRTC_TEST_OLD_BINDS"))((void(__cdecl*)())uintptr_t(0x478510))(); // _main_controls_setup_default_mappings (TEST ONLY switch: the old way, each PC's own table)
    memcpy(run,(void*)Table,Bytes);swapped=true;
    test_fast();own_fast=*(volatile int32_t*)FastText;
    if(!getenv("DRTC_TEST_FAST_TEXT_OWN"))*(volatile int32_t*)FastText=lsnet::run_fast_text?1:0;
    if((own_fast!=0)!=lsnet::run_fast_text){char m[96];snprintf(m,sizeof(m),"lockstep input: Fast Text %s for the run (the host's; this PC's is %s)",lsnet::run_fast_text?"on":"off",own_fast?"on":"off");log_line(m);}
    memset((void*)uintptr_t(0x951ec0),0,0x69); // (keys held before the sync: the game's key states, all up)
    if(getenv("DRTC_TEST_BINDS")){ // TEST ONLY: which keys the game's key ids are
        static auto from_sc=lockstep::sdl_fn<int32_t(__cdecl*)(int)>("SDL_GetKeyFromScancode");
        static auto sc_name=lockstep::sdl_fn<const char*(__cdecl*)(int)>("SDL_GetScancodeName");
        char m[1400];int n=snprintf(m,sizeof(m),"test: key ids:");
        for(int sc=1;sc<300&&n<1350;sc++){int32_t k=from_sc(sc);uint32_t a=uint32_t(k),fn=0x40ba60;__asm__ volatile("call *%1":"+a"(a):"r"(fn):"ecx","edx","memory","cc");
            if(a&&a<0x69)n+=snprintf(m+n,sizeof(m)-n," %u=%s",a,sc_name(sc));}
        log_line(m);
    }
    dump("own",own);if(memcmp(own,run,Bytes))dump("run",run);else log_line("lockstep input: this PC uses the default controls");
}
static void leave(){
    if(!swapped)return;swapped=false;
    memcpy((void*)Table,own,Bytes);*(volatile uint32_t*)0xa103a4=own_a4;*(volatile int32_t*)FastText=own_fast;
    log_line("lockstep input: own controls back");
}
// the options save writes the image of 0xa10380 (0x724 bytes) with _file_write (0x4035e0, called at 0x474f9f): in
// a run, the player's own controls go into the file, not the run's
static uint32_t __cdecl save_write(void *file,const void *data,uint32_t n){
    auto write=(uint32_t(__cdecl*)(void*,const void*,uint32_t))uintptr_t(0x4035e0);
    if(!swapped||data!=(void*)uintptr_t(0xa10380)||n!=0x724)return write(file,data,n);
    static uint8_t image[0x724];memcpy(image,data,n);memcpy(image+(Table-0xa10380),own,Bytes);
    *(uint32_t*)(image+0xa103a4-0xa10380)=own_a4;*(int32_t*)(image+FastText-0xa10380)=own_fast;
    return write(file,image,n);
}
static bool install(){
    uint8_t *site=(uint8_t*)uintptr_t(0x474f9f);int32_t rel;memcpy(&rel,site+1,4);
    if(site[0]!=0xE8||0x474f9f+5+rel!=0x4035e0){log_line("lockstep input: the options save isn't where expected; not hooked");return false;}
    DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    rel=int32_t(uint32_t(uintptr_t(&save_write))-(0x474f9f+5));memcpy(site+1,&rel,4);
    VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);return true;
}
// ---------------------------------------------------------------- this player's pad, from their own bindings
// The run's table (the defaults) gives the commands these controller buttons: attack X (2), use A (0), swap B (1),
// join Start (6); directions are the stick. Commands 8-10 (join, and the buddy logic's leave/switch) are the lobby's
// in a shared run, so they are never made from bindings (Start opens the private pause menu, ls_menu.h).
constexpr int Attack=5,Use=6,Swap=7;
static int run_button(int c){return c==Attack?2:c==Use?0:c==Swap?1:-1;}
static uint8_t key_of[512]; // SDL scancode -> the game's key id (its _translate_symbol of the key there), 0: none
static void map_keys(){
    static auto from_sc=lockstep::sdl_fn<int32_t(__cdecl*)(int)>("SDL_GetKeyFromScancode");
    for(int sc=0;sc<512;sc++){
        uint32_t a=from_sc?uint32_t(from_sc(sc)):0u,fn=0x40ba60;
        if(a)__asm__ volatile("call *%1":"+a"(a):"r"(fn):"ecx","edx","memory","cc"); // _translate_symbol(eax = SDL keycode)
        key_of[sc]=a<0x69?uint8_t(a):0;
    }
}
// a stick axis from this player's deadzone to the run's (the game's deadzone is per axis, _controls_joy_dir
// 0x430e00): below theirs is nothing, the rest spreads over the run's live range
static void rescale(int16_t &v,float own_dz,float run_dz){
    float a=std::fabs(v/32767.f);if(own_dz==run_dz||a<=0)return;
    if(a<own_dz){v=0;return;}
    float b=std::min(1.f,run_dz+(std::min(a,1.f)-own_dz)*(1-run_dz)/(1-own_dz));
    v=int16_t((v<0?-b:b)*32767);
}
// TEST ONLY: DRTC_TEST_KEYS="from-to:sc+sc,...": these keys (SDL scancodes) held from frame `from` to `to` (this
// copy's pad comes from them then, a test bot or not)
static bool test_keys(uint32_t f){
    static const char *t=getenv("DRTC_TEST_KEYS");if(!t)return false;
    bool any=false;static bool had[512];bool now[512]={};
    for(const char *q=t;*q;){unsigned a,b;int used=0;
        if(sscanf(q,"%u-%u:%n",&a,&b,&used)==2&&used&&f>=a&&f<=b){any=true;for(const char *k=q+used;*k&&*k!=',';){now[atoi(k)&511]=true;while(*k&&*k!='+'&&*k!=',')k++;if(*k=='+')k++;}}
        const char *e=strchr(q,',');if(!e)break;q=e+1;}
    for(int i=0;i<512;i++)if(now[i]||had[i]){lockstep::keys[i]=now[i];had[i]=now[i];}
    return any;
}
static lockstep::Pad pad(){
    using lockstep::keys;
    if(!swapped)return lockstep::local_pad(true);
    static bool mapped;if(!mapped){mapped=true;map_keys();}
    lockstep::Pad raw=lockstep::local_pad(false),out=raw; // (a controller's sticks and buttons)
    const bool walking=((int(__cdecl*)())uintptr_t(0x4069e0))()==0x4d1400; // (_state_current: on foot, no menu up)
    bool held[0x69]={};for(int sc=0;sc<512;sc++)if(keys[sc]&&key_of[sc])held[key_of[sc]]=true;
    static auto mouse_state=lockstep::sdl_fn<uint32_t(__cdecl*)(int*,int*)>("SDL_GetMouseState");
    static auto mouse_focus=lockstep::sdl_fn<void*(__cdecl*)()>("SDL_GetMouseFocus");
    const uint32_t mb=mouse_state&&mouse_focus&&mouse_focus()?mouse_state(nullptr,nullptr):0;
    // which of this player's keys and buttons their bindings use (for commands 1-7): those mean only that command
    bool key_used[0x69]={};uint32_t button_used=0;bool cmd[8]={};
    for(int c=1;c<8;c++)for(int sl=0;sl<2;sl++){
        const Bind &b=bind(own,0,c,sl);
        if(b.mode){if(b.key>=0&&b.key<21){button_used|=1u<<b.key;if(raw.buttons>>b.key&1)cmd[c]=true;}}
        else if(b.key>0&&b.key<0x69){key_used[b.key]=true;if(held[b.key])cmd[c]=true;}
        else if(b.key>=257&&b.key<=261&&walking&&(mb>>(b.key-257)&1))cmd[c]=true; // (Moki's mouse buttons; on foot only: in menus the click is the menu's)
    }
    out.buttons=raw.buttons&~button_used;
    for(int c=Attack;c<=Swap;c++)if(cmd[c])out.buttons|=1u<<run_button(c);
    // the stick: this player's deadzone -> the run's
    const float own_dz=*(const int32_t*)(own+0x1b0)/100.f,run_dz=*(const int32_t*)(run+0x1b0)/100.f;
    if(own_dz>0&&own_dz<1&&run_dz>0&&run_dz<1)for(int a=0;a<4;a++)rescale(out.axes[a],own_dz,run_dz);
    // keys the player's bindings don't use keep this mod's extra layout: WASD move; J attack, K/E use, L/Q swap;
    // Esc/P Start (the pause menu), Tab Back, 1/2 the shoulders; Enter confirms; Space confirms in menus (as in the
    // game, where Space and Enter answer any menu; on foot Space is the join key, which a run doesn't use)
    auto free_key=[&](int sc){return keys[sc]&&!(key_of[sc]&&key_used[key_of[sc]]);};
    int x=(cmd[4]||free_key(7))-(cmd[3]||free_key(4)),y=(cmd[2]||free_key(22))-(cmd[1]||free_key(26));
    const bool stick_idle=std::abs(int(out.axes[0]))<8000&&std::abs(int(out.axes[1]))<8000; // (a pushed stick wins)
    if(stick_idle&&(x||y)){out.axes[0]=int16_t(x*32767);out.axes[1]=int16_t(y*32767);}
    if(free_key(13))out.buttons|=1u<<2;                                  // J: attack
    if(free_key(14)||free_key(8)||free_key(40)||free_key(88))out.buttons|=1u<<0; // K/E/Enter/keypad Enter: use, confirm
    if(!walking&&free_key(44))out.buttons|=1u<<0;                        // Space: confirm in menus
    if(free_key(15)||free_key(20)||free_key(42))out.buttons|=1u<<1;       // L/Q/Backspace: swap, back
    if(free_key(41)||free_key(19))out.buttons|=1u<<6;                    // Esc/P: Start
    if(free_key(43))out.buttons|=1u<<4;if(free_key(30))out.buttons|=1u<<9;if(free_key(31))out.buttons|=1u<<10;
    return out;
}
// TEST ONLY: DRTC_TEST_SAVE_OPTIONS=frame: the game's options save at that frame of the run, then the file's bindings
// are checked against this player's own
static void test_save(uint32_t f){
    static const char *t=getenv("DRTC_TEST_SAVE_OPTIONS");if(!t||f!=uint32_t(atoi(t))||!swapped)return;
    ((void(__cdecl*)())uintptr_t(0x474f20))();
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\settings_v5.data",save_dir);
    uint8_t img[0x724]={};size_t n=0;if(FILE *fp=fopen(path,"rb")){n=fread(img,1,sizeof(img),fp);fclose(fp);}
    const bool mine=n==0x724&&!memcmp(img+(Table-0xa10380),own,Bytes),run_in=n==0x724&&!memcmp(img+(Table-0xa10380),run,Bytes);
    char m[160];snprintf(m,sizeof(m),"test: options saved in the run (%u bytes): file has %s; memory still the run's: %d",unsigned(n),mine?"OWN controls":run_in?"the RUN's controls":"other controls",!memcmp((void*)Table,run,Bytes));log_line(m);
}
}
static void ls_input_enter(){lsinput::enter();}
bool lsnet::own_fast_text(){lsinput::test_fast();return *(volatile int32_t*)lsinput::FastText!=0;} // (the host's own, before GO)
