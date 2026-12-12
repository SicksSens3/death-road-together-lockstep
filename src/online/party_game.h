// UVULA adapter, called only by the isolated game on its main thread.
#include <algorithm>
using drnet::Character;
static void eval_local(const char *word){FN(0x48fb60,void,const char*)(word);}
static void open_friend_picker(){eval_local("dr-invite-friends");}
static int state(){return FN(0x4069e0,int,void)();}
static bool at_title(){int s=state();return s==0x4d147c||s==0x4d145c;}
static void portable_text(char *out,size_t n,const char *src){
    memset(out,0,n);
    if(src)for(size_t i=0;i+1<n&&src[i];i++){unsigned char c=src[i];out[i]=(c>=32&&c<=126&&c!=34&&c!=92&&c!=36)?c:'?';}
}
static uint16_t &field(uint8_t *p,int off){return *reinterpret_cast<uint16_t*>(p+off);}
static uint8_t *custom(int i){return FN(0x428bd0,uint8_t*,int)(i);}
static const int parts[]={0xbe,0xc6,0xc8,0xca,0xc4,0xc0,0xc2};
static int (*rare_count)();
static const uint8_t *(*rare_at)(int);
static void (*resolve_appearance)(uint8_t*);
static void (*collect_rare)(uint8_t*);
static void *rare_events[512];
static int weapon_limit;
static int progress_action(int,int);
static const char *warning_label();
static int (*restore_rare)(uint8_t*,int,int,const char*);
static int local_slot(){
    if(!lobby_id)return 0;
    for(int i=0;i<4;i++)if(seats[i].id==self_id)return i;
    return -1;
}
static bool occupied(int i){return i>=0&&i<4&&(seats[i].id||(!lobby_id&&i==0));}
// A bot: a buddy seat (2-4) with a character but no player. It joins the run as an AI party member (the same way on
// every copy in lockstep: the seats go out before GO). Only the host (or a player alone) adds and changes bots.
static bool is_bot(int i){return i>=1&&i<4&&!seats[i].id&&seats[i].character.name[0];}
// a seat its player can change; a bot's, the host's (or a solo player's)
static bool editable(int i){return !party_active&&((occupied(i)&&(hosting||i==local_slot()))||(is_bot(i)&&(!lobby_id||hosting)));}
static bool engine_valid(const Character &c){
    if(!content_catalog.appearance(c))return false;
    if(game_mode&&c.name[0]){
        if(c.rare){
            if(!c.special||!c.slots||!c.health)return false;
            for(int i=0;i<4;i++){unsigned id=c.gear[i*2]|unsigned(c.gear[i*2+1])<<8;
                if(id>=unsigned(weapon_limit))return false;}
        }
    }
    return true;
}
static Character unavailable_character(){Character c{};c.female=2;return c;}
static Character describe(const uint8_t *src,bool rare=false){
    Character c{};if(!src||!src[28])return c;
    uint8_t image[0x2e0];memcpy(image,src,sizeof(image));if(resolve_appearance)resolve_appearance(image);
    // Profile cosmetics use 16-bit values (including private collection references).
    // Resolve locally, then reject unsupported values BEFORE narrowing to wire IDs.
    if(field(image,0x94)>1||field(image,0xd0)>1||field(image,0xd2)>255||
       (field(image,0xd4)&0x3fff)>255||field(image,0xd6)>255||
       field(image,0xd8)>255||field(image,0xda)>255||field(image,0xbc)>3)return unavailable_character();
    for(int offset:parts)if(field(image,offset)>255)return unavailable_character();
    portable_text(c.name,40,(char*)image+28);portable_text(c.perk,40,(char*)image+68);portable_text(c.trait,40,(char*)image+108);
    c.female=field(image,0x94)!=0;c.body=field(image,0xbc);c.large=field(image,0xd0)!=0;
    c.special=field(image,0xd2);c.specialHead=field(image,0xd4)&0x3fff;c.specialBody=field(image,0xd6);
    c.headLarge=(field(image,0xd4)&0x4000)?(field(image,0xd4)&0x8000)!=0:c.large;
    c.skin=field(image,0xd8);c.hair=field(image,0xda);
    for(int i=0;i<7;i++)c.parts[i]=field(image,parts[i]);
    for(int i=0;i<12;i++){float v;memcpy(&v,image+220+4*i,4);c.tint[i]=v>=1?255:v>0?uint8_t(v*255+.5f):0;}
    if(c.special&&(rare||field(image,0xd2))){
        c.rare=1;c.hasEvent=*(void*const*)(src+0x2dc)!=nullptr||rare_events[c.special+256*c.large]!=nullptr;
        c.slots=std::clamp<int>(src[684],1,3);c.health=std::clamp<int>(*(const int*)(src+320),1,64);
        for(int i=0;i<13;i++){c.stats[i]=std::clamp<int>((int8_t)src[457+i],-32,63);c.bonus[i]=std::clamp<int>((int8_t)src[483+i],-32,63);}
        for(int i=0;i<4;i++){int id=*(const int*)(src+(i?680+i*12:680));unsigned v=id>0&&id<weapon_limit?id:0;
            c.gear[2*i]=uint8_t(v);c.gear[2*i+1]=uint8_t(v>>8);}
        for(int i=0;i<3;i++){unsigned v=std::clamp(*(const int*)(src+688+12*i),0,999);
            c.stacks[2*i]=uint8_t(v);c.stacks[2*i+1]=uint8_t(v>>8);c.bound[i]=*(const int*)(src+696+12*i)!=0;}
        memcpy(c.flags,src+504,16);
    }
    return engine_valid(c)?c:unavailable_character();
}
static void apply_character(uint8_t *dest,const Character &c,bool full){
    if(!dest||!c.name[0]||!engine_valid(c))return;
    if(full&&c.rare){
        void *event=c.hasEvent?rare_events[c.special+c.large*256]:nullptr;
        if(event)*(void**)(dest+732)=event;
        else if(restore_rare)restore_rare(dest,c.large,c.special,c.name);
        dest[684]=c.slots;*(int*)(dest+320)=c.health;
        memcpy(dest+457,c.stats,13);memcpy(dest+483,c.bonus,13);
        for(int i=0;i<4;i++)*(int*)(dest+680+i*12)=c.gear[2*i]+256*c.gear[2*i+1];
        for(int i=0;i<3;i++){*(int*)(dest+688+12*i)=std::min(999,int(c.stacks[2*i])+256*c.stacks[2*i+1]);*(int*)(dest+696+12*i)=c.bound[i];}
        memcpy(dest+504,c.flags,16);
    }
    memcpy(dest+28,c.name,40);memcpy(dest+68,c.perk,40);memcpy(dest+108,c.trait,40);
    field(dest,0x94)=c.female;field(dest,0xbc)=c.body;field(dest,0xd0)=c.large;field(dest,0xd2)=c.special;
    field(dest,0xd4)=c.specialHead?c.specialHead|0x4000|(c.headLarge?0x8000:0):0;
    field(dest,0xd6)=c.specialBody;field(dest,0xd8)=c.skin;field(dest,0xda)=c.hair;
    for(int i=0;i<7;i++)field(dest,parts[i])=c.parts[i];
    for(int i=0;i<12;i++){float v=c.tint[i]/255.f;memcpy(dest+220+4*i,&v,4);}
}
#include "rare_library.h"
static bool receive_rare(const Character &c){
    if(!game_mode||!c.rare||!engine_valid(c)||!c.name[0])return false;
    if(collect_rare){
        uint8_t image[0x2e0]={};apply_character(image,c,true);collect_rare(image);
        if(native_owns(c))return true;
    }
    return local_rares::save(c);
}
static Character roll(){
    uint8_t *tmp=custom(255),saved[0x2e0];memcpy(saved,tmp,sizeof(saved));
    void *perk=*(void**)0x71e0f4,*trait=*(void**)0x71e0f0;
    FN(0x42c6b0,void,int)(255);Character c=describe(tmp);
    memcpy(tmp,saved,sizeof(saved));*(void**)0x71e0f4=perk;*(void**)0x71e0f0=trait;return c;
}
// an empty buddy seat clicked: a bot sits there (a random character); its card opens its picker (REMOVE BOT there)
static void add_bot(int i){
    if(i<1||i>3||party_active||(lobby_id&&!hosting)||occupied(i)||is_bot(i))return;
    seats[i]={};seats[i].character=roll();if(hosting)push_roster();
    char t[64];snprintf(t,sizeof(t),"lobby: bot in seat %d",i+1);log_line(t);
}
static void remove_bot(int i){
    if(!is_bot(i)||party_active||(lobby_id&&!hosting))return;
    seats[i]={};if(hosting)push_roster();
    char t[64];snprintf(t,sizeof(t),"lobby: bot left seat %d",i+1);log_line(t);
}
// The game's Leader and Buddy tabs preview these reserved custom-character slots.
static constexpr int run_draft_slots[]={255,254};
static auto &start_chars_created=*(int*)0x7d19a0;
static auto &solo_start=*(int*)0xa3f6b4;
static struct {
    bool prepared;
    uint64_t lobby;
    uint64_t players[2];
    int old_solo;
    uint8_t old_drafts[2][0x2e0];
} run_setup;

static void restore_run_setup(){
    if(!run_setup.prepared)return;
    for(int i=0;i<2;i++)memcpy(custom(run_draft_slots[i]),run_setup.old_drafts[i],sizeof(run_setup.old_drafts[i]));
    solo_start=run_setup.old_solo;
    run_setup.prepared=false;
}
static void prepare_run_setup(){
    restore_run_setup();
    if((lobby_id&&!hosting)||(!lobby_id&&!seats[0].character.name[0]))return;
    void *perk=*(void**)0x71e0f4,*trait=*(void**)0x71e0f0;
    if(!start_chars_created){
        for(int slot:run_draft_slots)FN(0x42c6b0,void,int)(slot);
        start_chars_created=1;
    }
    run_setup.prepared=true;
    run_setup.lobby=lobby_id;
    run_setup.old_solo=solo_start;
    for(int i=0;i<2;i++){
        run_setup.players[i]=seats[i].id;
        int slot=run_draft_slots[i];
        memcpy(run_setup.old_drafts[i],custom(slot),sizeof(run_setup.old_drafts[i]));
        if((occupied(i)||is_bot(i))&&seats[i].character.name[0]){
            FN(0x42c6b0,void,int)(slot);
            apply_character(custom(slot),seats[i].character,true);
        }
    }
    *(void**)0x71e0f4=perk;*(void**)0x71e0f0=trait;
    if(lobby_id||occupied(1)||is_bot(1))solo_start=!(occupied(1)||is_bot(1));
}
static bool has_run_draft(int i){
    return i>=0&&i<2&&run_setup.prepared&&run_setup.lobby==lobby_id&&run_setup.players[i]==seats[i].id;
}
static bool starting_slot(int i){
    return occupied(i)||is_bot(i)||(i==1&&!lobby_id&&has_run_draft(i)&&!solo_start);
}
static int create_starting_character(int i){
    if(!starting_slot(i))return 0;
    if(has_run_draft(i)){
        // Clone the exact draft the player saw, including edits in the setup tabs.
        auto *draft=custom(run_draft_slots[i]);
        if(!draft[28]||!engine_valid(describe(draft)))return 0;
        int id=FN(0x429010,int,void)();
        if(id>0){
            auto *dest=FN(0x428ae0,uint8_t*,int)(id);
            memcpy(dest,draft,sizeof(run_setup.old_drafts[0]));
            auto special=field(dest,0xd2),mode=field(dest,0xd0);
            if(special&&*(void**)(dest+732))
                *(void**)(dest+732)=(special<=167&&mode<=1)?rare_events[special+mode*256]:nullptr;
        }
        return id;
    }
    int id=FN(0x429a10,int,void)();
    if(id>0)apply_character(FN(0x428ae0,uint8_t*,int)(id),seats[i].character,true);
    return id;
}
static bool select_character(const Character &c){
    if(!editable(selected_seat))return false;
    if(!engine_valid(c)){set_status("Character unavailable: its cosmetics are not supported by this mod pack. No files will be transferred.");return false;}
    if(lobby_id&&!hosting){
        Peer &host=peers[0];return host.session.phase==drnet::Phase::Ready&&send_packet(host,Type::Pick,&c,sizeof(c));
    }
    seats[selected_seat].character=c;if(hosting)push_roster();return true;
}
static void broadcast(Type type,const uint8_t *data,size_t size){
    for(auto &p:peers)if(p.session.phase==drnet::Phase::Ready&&!send_packet(p,type,data,size))close_connection(p,"Party message failed");
}
static bool freeze_party(){
    // Validate every local/remote pick again before applying any of them to a run.
    for(int i=0;i<4;i++)if(occupied(i)||is_bot(i)){
        if(i<2&&has_run_draft(i)&&!engine_valid(describe(custom(run_draft_slots[i])))){
            set_status("The setup character uses cosmetics outside this mod pack. Choose a supported character.");return false;
        }
        if(!seats[i].character.name[0])seats[i].character=roll();
        if(!engine_valid(seats[i].character)){set_status("Choose a character supported by this mod pack before starting.");return false;}
    }
    if(hosting){
        if(!joinable(false))return false;
        for(auto &p:peers)if(p.connection&&p.session.phase!=drnet::Phase::Ready){joinable(true);return false;}
    }
    party_active=true;
    if(hosting){push_roster();eval_local("dr-sample-unlocks");}
    return true;
}
static int edit_pending=-1, draft_seat=-1, picker_pending=-1;
static Character edit_source;
static bool in_lobby_picker;
static void clean_title_history(){
    if(!at_title())return;
    FN(0x474760,void,void)();
    if(!at_title())FN(0x474780,void,int)(0x4d147c);
}
static void load_lobby_draft(){
    auto *draft=FN(0x42c910,uint8_t*,void)();
    apply_character(draft,edit_source,true);
    *(int*)0x71e248=1;
    *(void**)0x71e0f4=FN(0x489410,void*,int,const char*)(0,(char*)draft+68);
    *(void**)0x71e0f0=FN(0x489410,void*,int,const char*)(1,(char*)draft+108);
    draft_seat=edit_pending;
    edit_pending=-1;
}
static void enter_town(){
    if(lobby_id&&!hosting)return;
    if(!freeze_party())return;
    clean_title_history();
    uint8_t mode=1;if(hosting)broadcast(Type::Activity,&mode,1);
    town_session=true;FN(0x472010,void,void)();
}
// The game's setup screen (to-gamestart-setup, 0x459c60) with only its Game Mode tab: the same steps as the game's
// layout (0x459900), less the Leader and Buddy tabs (the lobby cards are the characters)
static void __cdecl mode_screen_layout(){
    if(!*(int*)0x7d19a0){ // (the setup drafts, as the game makes them the first time)
        FN(0x475710,void,void)();FN(0x42c6b0,void,int)(255);FN(0x42c6b0,void,int)(254);FN(0x475720,void,void)();*(int*)0x7d19a0=1;
    }
    FN(0x478ab0,void,void)();FN(0x476b10,void,int)(1);
    FN(0x478c20,void,void*)((void*)0x475140);FN(0x478c30,void,void*)((void*)0x4599e0); // Start, and Back
    FN(0x478bc0,void,const char*,void*)((const char*)0x4d5a34,(void*)0x4592b0); // "Game Mode", its page
    auto start=FN(0x478c40,uint8_t*,int)(1);
    if(start&&FN(0x458cb0,uint8_t,void)()){start[0xbd]=1;*(const char**)(start+0xc8)=(const char*)0x4d5a3e;*(int*)(start+8)=0;} // (a locked mode: no Start)
}
// Clicking a mode rebuilds the screen (0x458748 etc. call 0x459c50, which jumps to the game's full layout 0x459900):
// while our page is open that jump comes here instead, so the Leader and Buddy tabs never come back.
static bool mode_page_open;
static void __cdecl refresh_setup_layout(){if(mode_page_open)mode_screen_layout();else FN(0x459900,void,void)();}
static void hook_setup_refresh(){
    static bool done;if(done)return;done=true;
    uint8_t *site=(uint8_t*)uintptr_t(0x459c50);int32_t rel;memcpy(&rel,site+1,4);
    if(site[0]!=0xE9||0x459c50+5+rel!=0x459900){log_line("lobby: setup refresh not found; the mode page may show all tabs");return;}
    DWORD old;if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return;
    rel=int32_t(uint32_t(uintptr_t(&refresh_setup_layout))-(0x459c50+5));memcpy(site+1,&rel,4);
    VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
}
static void open_mode_screen(){
    hook_setup_refresh();mode_page_open=true;
    FN(0x478190,void,int)(0xb);FN(0x478b10,void,void)();FN(0x48ae20,void,void*)((void*)mode_screen_layout);
}
static void enter_run(){
    if(lobby_id&&!hosting)return;
    // lockstep with guests in the lobby: START begins the shared run on every copy at once (ls_net.h). The seats'
    // characters are checked and the missing ones rolled here, and the final roster goes out before GO.
    // a lockstep lobby: PICK GAME MODE opens the game's own Game Mode page (its big buttons with icons). Its Start
    // keeps the mode and comes back here (the session handler is wrapped to ask party action 60 first); the run
    // starts once everyone, the host too, has pressed READY UP (lsnet::lobby_tick, then ls_lobby_go).
    if(ls_online&&lobby_id&&hosting){
        if(const char *t=getenv("DRTC_LS_TEST_MODE")){ // TEST ONLY: this mode, without the mode screen (and ready)
            lsnet::mode=std::max(0,lsnet::mode_index(t));lsnet::ready_mask|=1;log_line("lockstep lobby: host pressed START (test mode)");return;
        }
        lsnet::ready_mask&=uint8_t(~1u); // (choosing again: ready again after)
        clean_title_history();log_line("lockstep lobby: host chooses the mode");
        lsnet::ensure_lobby_wrap();
        // (SharedSlot: the shared run's slot, so no save of the host's is touched; 26: the setup drafts as usual)
        char c[96];snprintf(c,sizeof(c),"%d saveslot! 0 26 dr-party-action drop",lsnet::SharedSlot);eval_local(c);
        open_mode_screen();
        return;
    }
    clean_title_history();
    if(lobby_id&&hosting){uint8_t setup=6;broadcast(Type::Activity,&setup,1);setup_announced=true;} // guests: waiting screen
    FN(0x471fe0,void,void)();
}
static void ls_lobby_go(){ // the countdown ended: the shared run starts on every copy
    if(!freeze_party())return;
    party_active=false; // (the host-streaming run isn't used; the copies run the game themselves)
    lsnet::host_start_new();
    joinable(true); // (friends can still come in: they join the run at its next stop on the road, ls_net.h regroup)
}
static int progress_baseline[128];
static void received_award(unsigned key,unsigned amount){
    if(!game_mode)return;
    // Only bounded integer arguments enter this fixed local vocabulary.
    char cmd[72];snprintf(cmd,sizeof(cmd),"%u %u dr-party-award",key,amount);eval_local(cmd);
}
static void earned(int key,int amount){
    if(!hosting||!party_active||key<0||key>=128||amount<1||amount>99)return;
    uint8_t body[]={uint8_t(key),uint8_t(amount)};broadcast(Type::Award,body,2);
}
extern "C" void *dr_make_invite_callback();
static_assert(sizeof(GameLobbyJoinRequested_t)==16,"Steam invite payload");
struct LobbyInvite { uint64_t lobby, sender, deadline; };
static SRWLOCK invite_lock=SRWLOCK_INIT;
static LobbyInvite queued_invite{};
static void queue_invite(CSteamID lobby,uint64_t sender){
    if(!lobby.IsValid()||!lobby.IsLobby()||(sender&&!drnet::individual_steam_id(sender)))return;
    AcquireSRWLockExclusive(&invite_lock);
    queued_invite={lobby.ConvertToUint64(),sender,GetTickCount64()+120000};
    ReleaseSRWLockExclusive(&invite_lock);
}
extern "C" void dr_on_steam_invite(void *v){
    if(!v)return;
    auto &e=*static_cast<GameLobbyJoinRequested_t*>(v);
    queue_invite(e.m_steamIDLobby,e.m_steamIDFriend.ConvertToUint64());
}
static void show_invite_status(const char *message){
    set_status(message);invite_notice=game_mode;set_join_notice(message);
}
static void pump_invite(){
    if(invite_notice&&at_title()){invite_notice=false;eval_local("dr-online-status topmsg");}
    if(command||(!at_title()&&!in_lobby_picker))return;
    AcquireSRWLockExclusive(&invite_lock);
    auto invite=queued_invite;queued_invite={};
    ReleaseSRWLockExclusive(&invite_lock);
    if(!invite.lobby)return;
    if(invite.deadline<GetTickCount64()||lobby_id||pending_call||preview_busy()){
        log_line("Steam invite expired or another lobby action is active.");return;
    }
    if(invite.sender&&!friend_and_allowed(invite.sender)){show_invite_status("The inviting player is not a Steam friend.");return;}
    approved_host=invite.sender;accepted_lobby=owner_from_invite=invite.lobby;command=2;
    set_status("Accepted Steam invite. Checking the lobby...");
}
static void register_invites(){
    char startup[24]{};
    DWORD size=GetEnvironmentVariableA("DRTC_CONNECT_LOBBY",startup,sizeof(startup));
    if(size&&size<=20&&strspn(startup,"0123456789")==size){
        char *end=nullptr;uint64_t id=strtoull(startup,&end,10);
        if(*end==0&&id!=UINT64_MAX)queue_invite(CSteamID(id),0);
    }
    auto *on_invite=static_cast<CCallbackBase*>(dr_make_invite_callback());
    p_SteamAPI_RegisterCallback(on_invite,GameLobbyJoinRequested_t::k_iCallback);
}

static uint64_t friend_page_ids[5];
static int friend_page;
static void party_number(void *vm){
    int op=FN(0x425560,int,void*)(vm);
    // a lockstep new run (start-game1): every copy recruits the lobby seats' characters, from the same seat list
    if((lsnet::start_new||lsnet::recruiting)&&(lsnet::loading||(lsnet::active&&!lsnet::over))&&(op==12||op==13||op==14||op==110)){
        int arg=FN(0x425560,int,void*)(vm),result=0;
        if(op==14)result=1;
        else if(op==110)result=is_bot(arg);
        else if(arg>=0&&arg<4&&((arg<lsnet::players&&occupied(arg))||is_bot(arg))){
            if(op==12)result=1;
            else{int id=FN(0x429a10,int,void)();if(id>0)apply_character(FN(0x428ae0,uint8_t*,int)(id),seats[arg].character,true);result=id;lsnet::seat_char[arg]=id;
                char t[96];snprintf(t,sizeof(t),"lockstep start: seat %d (%s) is character %d",arg+1,is_bot(arg)?"bot":"player",id);log_line(t);}
        }
        FN(0x424b00,void,void*,int)(vm,result);return;
    }
    // the new session starting on the host of a lockstep lobby (dr-ls-lobby-new, above): the mode screen's Start.
    // Keep the mode, mark the host ready and go back to the lobby instead of starting a run alone (1: stop there)
    if(op==61){lsnet::took=FN(0x425560,int,void*)(vm);FN(0x424b00,void,void*,int)(vm,0);return;} // lsnet::vm_value
    if(op==60){
        FN(0x425560,int,void*)(vm);int result=0;
        {char t[120];snprintf(t,sizeof(t),"lockstep lobby: new session asked (need %d active %d loading %d)",lsnet::lobby_need(),lsnet::active,lsnet::loading);log_line(t);}
        if(ls_online&&lobby_id&&hosting&&!lsnet::active&&!lsnet::loading){
            // (no script calls from inside this one: the mode is read on the next tick, ls_net.h lobby_tick)
            restore_run_setup();lsnet::back_to_title=true;result=1; // (the host still readies up in the lobby)
        }
        FN(0x424b00,void,void*,int)(vm,result);return;
    }
    // in a lockstep run every copy answers like the offline word (2drop 0): the scripts that ask whether this
    // copy is the party's host or a guest would otherwise run different game code on different copies
    if(!drlocal::guest_console_allows(op,lobby_id&&!hosting,console_captures())||lsnet::loading||(lsnet::active&&!lsnet::over)){
        if(op==53)FN(0x425670,const char*,void*)(vm);
        else FN(0x425560,int,void*)(vm);
        if(op==54)FN(0x424b80,void,void*,const char*)(vm,"");
        else FN(0x424b00,void,void*,int)(vm,0);
        return;
    }
    if(op==53){
        const char *save=FN(0x425670,const char*,void*)(vm);
        resume_saved_run(save);FN(0x424b00,void,void*,int)(vm,0);return;
    }
    int arg=FN(0x425560,int,void*)(vm),result=0;
    if(op==54){FN(0x424b80,void,void*,const char*)(vm,saved_owner(arg));return;}
    if(op==55){
        bool ready=!lobby_id||hosting;
        if(lobby_id&&hosting){
            for(const auto &p:peers)if(p.connection&&p.session.phase!=drnet::Phase::Ready)ready=false;
            ready=ready&&joinable(false);
        }
        FN(0x424b00,void,void*,int)(vm,ready);return;
    }
    if(op==56){FN(0x424b00,void,void*,int)(vm,wait_option(arg));return;}
    if(op==59){FN(0x424b00,void,void*,int)(vm,local_cheats.effective(lobby_id&&!hosting));return;}
    if(op==drlocal::PingOption){FN(0x424b00,void,void*,int)(vm,ping_option(arg));return;}
    if(op==drlocal::ConsoleOption){FN(0x424b00,void,void*,int)(vm,console_option(arg));return;}
    if(op==52){
        char path[MAX_PATH];
        snprintf(path,sizeof(path),"%s\\cloud-%llu.ini",config_dir,self_id);
        bool enabled=self_id&&GetPrivateProfileIntA("Cloud","Enabled",0,path)!=0;
        if(arg==1&&self_id&&WritePrivateProfileStringA("Cloud","Enabled",enabled?"0":"1",path))enabled=!enabled;
        FN(0x424b00,void,void*,int)(vm,enabled);return;
    }
    if(op==51){FN(0x424b00,void,void*,int)(vm,arg>=0&&arg<16?guest_rule(9+arg):0);return;}
    // friend codes (invite_code.h): 62 copies ours (arg 1: a new code first), 63 joins with the one on the clipboard
    // EXTRA > CHECK GAME FILES: runs the check here (a second or so) and answers how many files are wrong
    if(op==98){filecheck::state=1;filecheck::run(nullptr);FN(0x424b00,void,void*,int)(vm,int(filecheck::findings.size()));return;}
    if(op==62){FN(0x424b00,void,void*,int)(vm,invite_code::copy(arg==1));return;}
    if(op==63){FN(0x424b00,void,void*,int)(vm,invite_code::join());return;}
    // bots (before the progression's range, 35 and up): 110 is seat arg a bot, 111 REMOVE BOT (the picker's seat)
    if(op==110){FN(0x424b00,void,void*,int)(vm,is_bot(arg));return;}
    if(op==111){remove_bot(selected_seat);FN(0x424b00,void,void*,int)(vm,0);return;}
    if(op>=35){FN(0x424b00,void,void*,int)(vm,progress_action(op,arg));return;}
    switch(op){
    case 0: result=local_slot();break;
    case 1: result=editable(arg);if(result)selected_seat=arg;break;
    case 2: result=select_character(roll());break;
    case 3: result=select_character({});break;
    case 4: if(arg>=0&&arg<96){auto c=custom(arg+2);if(c&&c[28])result=select_character(describe(c));}break;
    case 5: if(arg>=0&&arg<library_size())result=select_character(library_character(arg));break;
    case 6: result=library_size();break;
    case 7: result=selected_seat;break;
    case 8: if(editable(selected_seat)&&may_copy_pick(seats[selected_seat].character)){
        edit_source=seats[selected_seat].character;
        edit_pending=selected_seat;result=1;
    }break;
    case 9: if(draft_seat==selected_seat)result=select_character(describe(custom(1)));break;
    case 25: result=draft_seat==selected_seat;break;
    case 10: result=lobby_id?(hosting?1:2):0;break;
    case 11: result=open_lobby;break;
    case 12: result=starting_slot(arg);break;
    case 13: result=create_starting_character(arg);if(!is_bot(arg))mission_character(arg,result);break; // (a bot isn't a player's survivor)
    case 14: if((!lobby_id||hosting)&&(lobby_id||seats[0].character.name[0])){
        result=party_active||freeze_party();if(result&&!town_session&&!in_shared_run){
            in_shared_run=true;setup_announced=false;uint8_t activity=2;if(hosting)broadcast(Type::Activity,&activity,1);
        }
    }break;
    case 15: result=party_active;break;
    case 16: if(hosting&&arg>=0&&arg<5){auto id=friend_page_ids[arg];bool was_granted=granted(id);if(id&&friend_and_allowed(id)&&grant(id)){
        result=p_SteamAPI_ISteamMatchmaking_InviteUserToLobby(matchmaking,lobby_id,id);if(result)removed_guests.erase(std::remove(removed_guests.begin(),removed_guests.end(),id),removed_guests.end());if(!result&&!was_granted)for(auto &g:guests)if(g==id)g=0;set_status(result?"Steam invitation sent.":"Steam could not send the invitation.");}}break;
    case 17: if(available){int n=p_SteamAPI_ISteamFriends_GetFriendCount(friends_api,k_EFriendFlagImmediate);
        friend_page=std::clamp(arg,0,std::max(0,(n-1)/5));for(int i=0;i<5;i++){int offset=5*friend_page+i;friend_page_ids[i]=offset<n?p_SteamAPI_ISteamFriends_GetFriendByIndex(friends_api,offset,k_EFriendFlagImmediate):0;}result=n;}break;
    case 21: if(editable(selected_seat)&&may_copy_pick(seats[selected_seat].character)){
        for(int j=0;j<96;j++)if(!custom(j+2)[28]){
            auto c=seats[selected_seat].character;auto dest=custom(j+2);
            FN(0x42c6b0,void,int)(j+2);apply_character(dest,c,true);eval_local("filesave{ save-custchars }");result=j+1;break;
        }
    }break;
    case 24: if(available&&!lobby_id&&!pending_call&&arg>=0&&arg<5){
        uint64_t id=friend_page_ids[arg];FriendGameInfo_t game{};
        if(id&&friend_and_allowed(id)&&p_SteamAPI_ISteamFriends_GetFriendGamePlayed(friends_api,id,&game)
              &&game.m_gameID.AppID()==252610&&game.m_steamIDLobby.IsValid()&&game.m_steamIDLobby.IsLobby()){
            owner_from_invite=0;approved_host=id;accepted_lobby=game.m_steamIDLobby.ConvertToUint64();command=2;result=1;
        }else set_status("This friend has no visible Death Road lobby.");
    }break;
    case 23: weapon_limit=arg;break;
    case 22: if(arg>=0&&arg<4)result=seats[arg].character.name[0]!=0;break;
    case 26: prepare_run_setup();break;
    case 27: restore_run_setup();break;
    case 31: result=mission_owned(arg);break;
    case 34: result=guest_rule(arg);break;
    case 32: result=lobby_id&&hosting&&town_session&&party_active;break;
    case 28: case 29: case 30: case 33: result=vote_setting(op,arg);break;
    case 18: earned(0,arg);break;
    case 19: if(arg>=0&&arg<128)result=progress_baseline[arg];break;
    case 20: if(hosting&&arg>=0&&arg<128*128){int key=arg/128,val=arg%128;
        if(progress_baseline[key]>=0&&val>progress_baseline[key])earned(key,val);
        progress_baseline[key]=val;}break;
    }
    FN(0x424b00,void,void*,int)(vm,result);
}
static const char *persona(uint64_t id){return available&&id?(id==self_id?p_SteamAPI_ISteamFriends_GetPersonaName(friends_api):p_SteamAPI_ISteamFriends_GetFriendPersonaName(friends_api,id)):"You";}
static void party_label(void *vm){
    int op=FN(0x425560,int,void*)(vm),i=FN(0x425560,int,void*)(vm);const char *s="";
    if(console_captures()){
        static const char *labels[]={"P1","P2","P3","P4"};
        FN(0x424b80,void,void*,const char*)(vm,op==0&&i>=0&&i<4?labels[i]:"");return;
    }
    // CHECK GAME FILES (filecheck.h): 20 = finding i ("" past the end), 21 = the summary; long paths, not cut to 40
    if(op==20||op==21){const char *t=op==21?filecheck::summary:i>=0&&size_t(i)<filecheck::findings.size()?filecheck::findings[i].c_str():"";
        FN(0x424b80,void,void*,const char*)(vm,filecheck::done()?t:"");return;}
    if(op==0&&i>=0&&i<4)s=occupied(i)?persona(seats[i].id):is_bot(i)?"Bot":"Empty seat";
    if(op==1&&i>=0&&i<4)s=seats[i].character.name[0]?seats[i].character.name:"?";
    if(op==2&&i>=0&&i<96&&engine_valid(describe(custom(i+2))))s=(char*)custom(i+2)+28;
    Character entry{};if(op==3&&i>=0&&i<library_size()){entry=library_character(i);if(engine_valid(entry))s=entry.name;}
    if(op==4&&i>=0&&i<5&&friend_page_ids[i])s=persona(friend_page_ids[i]);
    if(op==5)s=vote_setting_text();
    if(op==6)s=warning_label();
    if(op==7)s=road_crew_name(i);
    if(op==8)s=wait_label();
    char safe[40];portable_text(safe,sizeof(safe),s);FN(0x424b80,void,void*,const char*)(vm,safe);
}
static void qa_seats(void *vm){
    if(lobby_id||pending_call||!getenv("DRTC_RARE_QA_FILE"))return;
    for(int i=1;i<4;i++){seats[i].id=(uint64_t(1)<<56) | (uint64_t(1)<<52) | (uint64_t(1)<<32) | unsigned(39734282+i);seats[i].character=i==3?Character{}:roll();}
}
static void qa_foreign_rare(void *vm){
    auto c=seats[0].character;portable_text(c.name,sizeof(c.name),"Guest Wrestler");
    int id=FN(0x429a10,int,void)();
    if(id>0)apply_character(FN(0x428ae0,uint8_t*,int)(id),c,true);
    FN(0x424b00,void,void*,int)(vm,id);
}
static void event_entry(void *vm){
    int id=FN(0x425560,int,void*)(vm);void *w=FN(0x425370,void*,void*)(vm);if(id>0&&id<512)rare_events[id]=w;
}
static void qa_content(void *vm){
    bool ok=content_catalog.ready;
    Character sample=roll(),bad=sample;ok&=sample.name[0]&&engine_valid(sample);
    bad.parts[0]=uint8_t(content_catalog.parts[sample.female][0]);ok&=!engine_valid(bad);
    bad=sample;bad.parts[0]=uint8_t(content_catalog.parts[sample.female][0]-1);ok&=engine_valid(bad);
    bad=sample;bad.specialHead=255;ok&=!engine_valid(bad);
    uint8_t image[0x2e0];memcpy(image,custom(253),sizeof(image));
    FN(0x42c6b0,void,int)(253);
    field(custom(253),parts[0])=0x7fff;ok&=!engine_valid(describe(custom(253)));
    field(custom(253),parts[0])=256+sample.parts[0];ok&=!engine_valid(describe(custom(253)));
    memcpy(custom(253),image,sizeof(image));
    // A large head on a normal body must retain its mode through serialization.
    sample.specialHead=1;sample.headLarge=1;
    if(engine_valid(sample)){
        memset(image,0,sizeof(image));apply_character(image,sample,false);
        auto copy=describe(image);ok&=engine_valid(copy)&&copy.headLarge==1&&copy.specialHead==1;
    }else ok=false;
    FN(0x424b00,void,void*,int)(vm,ok);
}
static void bind_party(){
    memset(rare_events,0,sizeof(rare_events));
    HMODULE mod=GetModuleHandleA("dr_rare_unlocks.dll");
    collect_rare=resolve<decltype(collect_rare)>(mod,"dr_party_collect");
    rare_count=resolve<decltype(rare_count)>(mod,"dr_party_rare_count");rare_at=resolve<decltype(rare_at)>(mod,"dr_party_rare");
    restore_rare=resolve<decltype(restore_rare)>(mod,"dr_party_restore_rare");resolve_appearance=resolve<decltype(resolve_appearance)>(mod,"dr_party_appearance");
    void *vm=(void*)0xa3fb20;
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-party-action-native",(void*)party_number,0);
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-party-label-native",(void*)party_label,0);
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-party-import-event",(void*)event_entry,0);
    if(getenv("DRTC_RARE_QA_FILE"))FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-qa-seats",(void*)qa_seats,0);
    if(getenv("DRTC_RARE_QA_FILE"))FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-qa-foreign",(void*)qa_foreign_rare,0);
    if(getenv("DRTC_RARE_QA_FILE"))FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-qa-content",(void*)qa_content,0);
    eval_local("' dr-party-action-native to dr-party-action ' dr-party-label-native to dr-party-label");
    eval_local("weapondef{ WEAPON_COUNT } 23 dr-party-action drop ' dr-party-import-event dr-install-event-refs");
}
static uint8_t *btn(int i){return (uint8_t*)0x6ca300+0x150*i;}
static void position(uint8_t *b,float x,float y,float w,float h){
    float sw=FN(0x404e00,float,void)(),sh=FN(0x404e20,float,void)();
    *(float*)(b+16)=sw*x;*(float*)(b+20)=sh*y;
    FN(0x41ca70,void,void*,float)(b,sw*w);FN(0x41caf0,void,void*,float)(b,sh*h);
}
static char name_labels[4][48],character_labels[4][32];
static void uppercase_title_label(char *label){
    for(;*label;label++){
        if(*label>='a'&&*label<='z')*label-=('a'-'A');
    }
}
static bool check_portrait_draws;
static unsigned drawn_portraits;
static int atlas_sprite_count(){
    int count=0;
    // Each native atlas has 16 independent draw batches.
    for(int atlas=0;atlas<16;atlas++)for(int group=0;group<16;group++)
        count+=*(int*)(0x50c020+atlas*0x1e4+group*0x1c+0x24);
    return count;
}
static void draw_head(const Character &character,int seat,double x,double y,double scale){
    // The head renderer converts its input into a current-roster character ID.
    // Borrow a roster entry for the draw and restore it before returning.
    auto *portrait=FN(0x428ae0,uint8_t*,int)(255);
    uint8_t saved_character[0x2e0],saved_turtle[96];
    memcpy(saved_character,portrait,sizeof(saved_character));
    memset(portrait,0,sizeof(saved_character));
    apply_character(portrait,character,false);
    for(int offset=268;offset<=280;offset+=4)*(float*)(portrait+offset)=1.f;

    auto *turtle=(void*)0x4d10c0;
    memcpy(saved_turtle,turtle,sizeof(saved_turtle));
    FN(0x409ca0,void,double,double)(x,y);
    FN(0x409ce0,void,double)(scale);
    int before=check_portrait_draws?atlas_sprite_count():0;
    FN(0x4b6880,void,void*)(portrait);
    if(check_portrait_draws&&atlas_sprite_count()>=before+2)drawn_portraits|=1u<<seat;
    memcpy(portrait,saved_character,sizeof(saved_character));
    memcpy(turtle,saved_turtle,sizeof(saved_turtle));
}
static void draw_character_card(uint8_t *button,const Character &character,int seat){
    const double x=*(float*)(button+0x10),y=*(float*)(button+0x14);
    const double height=FN(0x404e20,float,void)()*.1;
    draw_head(character,seat,x,y-height*.06,height/35.); // (low enough that the hair clears the card's frame)
    // The button draws its name after the callback, below the portrait.
    FN(0x409ca0,void,double,double)(x,y+height*.25);
}
static int card(void *button,int event){
    auto *b=(uint8_t*)button;int tag=*(int*)(b+4);
    if(tag<0||tag>=8)return 0;
    int i=tag%4;
    if(event==3){
        FN(0x47acf0,int,void*,int)(b,event);
        if(editable(i))picker_pending=i;
        else if(!occupied(i)&&!is_bot(i))add_bot(i);
        return 1;
    }
    if(event==7&&tag==0&&at_title()){version_label();join_notice_label();if(lobby_id&&!hosting&&host_setting_up&&!party_active)setup_waiting_label();}
    if(event==7&&tag<4){
        const auto &c=seats[i].character;
        if((occupied(i)||is_bot(i))&&c.name[0]&&engine_valid(c))draw_character_card(b,c,i);
        // your vote tag, on the right of your card; in a lockstep lobby only once you're ready (the ready mark)
        if(occupied(i)&&(!ls_online||!lobby_id||lsnet::active||(lsnet::ready_mask&(1u<<i))))lobby_tag(b,i);
        int r=FN(0x47acf0,int,void*,int)(b,event);
        if(occupied(i))lobby_border(b,i); // (a player's card: framed in their spray colour)
        return r;
    }
    return FN(0x47acf0,int,void*,int)(b,event);
}
static void leave_lobby(){if(lobby_id&&!pending_call)leave(true);}
static void open_extra(){eval_local("dr-extra");}
static void invite(){if(guest_on_road&&!hosting){road_pause_key();return;}if(lobby_id&&!hosting)return;command=3;}
static void ready_up(){ // READY UP (everyone in a lockstep lobby; the host after picking the mode)
    if(!ls_online||!lobby_id||party_active||lsnet::active||lsnet::loading)return;
    if(!hosting){lsnet::toggle_ready();return;}
    if(lsnet::mode<0&&!(lsnet::ready_mask&1)){set_status("Pick a game mode first.");return;}
    lsnet::ready_mask^=1;log_line(lsnet::ready_mask&1?"lockstep lobby: host ready":"lockstep lobby: host not ready");
}
static void toggle(){if(guest_on_road&&!hosting)eval_local("dr-road-roster");else if(ls_online&&lobby_id&&!hosting&&!party_active)lsnet::toggle_ready();else command=6;}
static uint8_t *title_control(void *callback,int tag=-1){
    for(int i=0;i<*(int*)0x6ca2e0;i++){
        auto b=btn(i);
        if(*(void**)(b+0xe4)==callback&&(tag<0||*(int*)(b+4)==tag))return b;
        if(*(uintptr_t*)(b+0xe4)==0x47b960&&*(void**)(b+0xe8)==callback)return b;
    }
    return nullptr;
}
static void kick_selected();
static bool online_control(uint8_t *b){
    auto action=*(void**)(b+0xe8);
    return *(void**)(b+0xe4)==(void*)card||(*(uintptr_t*)(b+0xe4)==0x47b960&&
        (action==(void*)invite||action==(void*)toggle||action==(void*)ready_up||action==(void*)leave_lobby||action==(void*)kick_selected));
}
static bool free_area(float x,float y,float w,float h,const uint8_t *first=nullptr,const uint8_t *second=nullptr,bool include_online=false){
    float sw=FN(0x404e00,float,void)(),sh=FN(0x404e20,float,void)();
    for(int i=0;i<*(int*)0x6ca2e0;i++){
        auto b=btn(i);if(b==first||b==second||(!include_online&&online_control(b))||b[0xbd])continue;
        if(std::abs(*(float*)(b+16)-sw*x)<(*(float*)(b+0x20)+sw*w)*.5f&&
           std::abs(*(float*)(b+20)-sh*y)<(*(float*)(b+0x24)+sh*h)*.5f)return false;
    }
    return true;
}
#include "lobby_ui.h"
// Use the feature pack's left column only when its three original rows and
// the destination are intact. Other title layouts keep EXTRA in a separate free area.
static bool place_extra_in_menu(uint8_t *button){
    const char *labels[]={"START GAME","CUSTOM CHARACTERS","UNLOCKS"};
    uint8_t *rows[3]={};
    constexpr float x=.201f,y=.541f,step=.05225f,w=.267f,h=.042f;
    float sw=FN(0x404e00,float,void)(),sh=FN(0x404e20,float,void)();
    for(int i=0;i<*(int*)0x6ca2e0;i++){
        auto b=btn(i);auto label=*(const char**)(b+0xc8);
        if(!label||b[0xbd])continue;
        for(int j=0;j<3;j++)if((!strcmp(label,labels[j])||(j==0&&*(void**)(b+0xe8)==(void*)enter_run))&&
            std::abs(*(float*)(b+16)-x*sw)<1&&std::abs(*(float*)(b+20)-(y+j*step)*sh)<1&&
            std::abs(*(float*)(b+32)-w*sw)<1&&std::abs(*(float*)(b+36)-h*sh)<1)rows[j]=b;
    }
    if(!rows[0]||!rows[1]||!rows[2])return false;
    if(free_area(x,y+3*step,w,h,button)){
        position(button,x,y+3*step,w,h);return true;
    }
    for(int j=0;j<3;j++)
        if(!free_area(x,y+j*step,w,h,button,rows[j]))return false;
    if(!free_area(x,y-step,w,h,button))return false;
    for(int j=0;j<3;j++)position(rows[j],x,y+(j-1)*step,w,h);
    position(button,x,y+2*step,w,h);return true;
}
static void title_layout(){
    int n=*(int*)0x6ca2e0;
    if(n<2)return;
    for(int j=0;j<n;j++){
        auto b=btn(j);
        if(*(uintptr_t*)(b+0xe8)==0x471fe0)*(void**)(b+0xe8)=(void*)enter_run;
        if(*(uintptr_t*)(b+0xe8)==0x472010)*(void**)(b+0xe8)=(void*)enter_town;
    }
    static bool extra_in_menu;
    if(!title_control((void*)leave_lobby)){
        if(n>287)return;
        for(int i=0;i<8;i++){
            auto b=FN(0x41cb70,uint8_t*,float,float,int,const char*,void*)(0,0,i,i<4?character_labels[i]:name_labels[i-4],(void*)card);
            *(int*)(b+4)=i;*(int*)(b+8)=128;
        }
        const char *labels[]={"INVITE FRIENDS","OPEN LOBBY: OFF","LEAVE LOBBY"};
        void (*actions[])()={invite,toggle,leave_lobby};
        for(int i=0;i<3;i++){
            auto b=FN(0x41cb70,uint8_t*,float,float,int,const char*,void*)(0,0,0,labels[i],(void*)0x47b960);
            *(void**)(b+0xe8)=(void*)actions[i];*(int*)(b+8)=128;
        }
        extra_in_menu=place_extra_in_menu(action_button("EXTRA",open_extra));
    }
    if(!title_control((void*)ready_up)&&title_control((void*)leave_lobby))action_button("READY UP",ready_up);
    if(auto b=title_control((void*)enter_run)){
        static const char *native;static bool hidden;if(!native)native=*(const char**)(b+0xc8);
        static char label[48];
        const bool ls_lobby=ls_online&&lobby_id&&!party_active;
        if(ls_lobby){
            snprintf(label,sizeof(label),"%s",lsnet::mode<0?"PICK GAME MODE":lsnet::mode_titles[lsnet::mode]);
            *(const char**)(b+0xc8)=label;b[0xbe]=!hosting;
        }else{*(const char**)(b+0xc8)=native;b[0xbe]=0;}
        const bool hide_it=ls_lobby&&!hosting&&lsnet::mode<0;
        if(hide_it&&!hidden){hidden=true;b[0xbd]=1;*(float*)(b+24)=-4.f*FN(0x404e00,float,void)();}
        else if(!hide_it&&hidden){hidden=false;b[0xbd]=0;*(float*)(b+24)=0;}
    }
    auto extra=title_control((void*)open_extra);
    if(!extra)return;
    auto hide=[](uint8_t *b){
        b[0xbd]=1;
        *(float*)(b+24)=-4.f*FN(0x404e00,float,void)();
    };
    auto show=[](uint8_t *b,float x,float y,float w,float h){
        position(b,x,y,w,h);*(float*)(b+24)=0;b[0xbd]=0;
    };
    auto place_free=[&](uint8_t *b){
        for(int r=0;r<18;r++)for(int c=0;c<4;c++){
            float x=.14f+c*.24f,y=.04f+r*.054f;
            if(free_area(x,y,.21f,.045f,b,nullptr,true)){
                show(b,x,y,.21f,.045f);return;
            }
        }
    };
    if(!extra_in_menu)hide(extra);
    // Death Road Together: while the host sets up the run, a guest keeps the lobby cards (to pick a character)
    // and leaving, nothing else.
    if(lobby_id&&!hosting&&host_setting_up&&!party_active){
        for(int j=0;j<n;j++){auto b=btn(j);
            if(*(void**)(b+0xe8)!=(void*)card&&*(void**)(b+0xe4)!=(void*)card&&b!=title_control((void*)leave_lobby))hide(b);}
    }
    // Death Road Together: a guest on the road sees the road, not the title's menus (pause stays on Esc, Space or
    // the pad's Start), the same as the host while driving.
    if(lobby_id&&!hosting&&party_active&&guest_on_road&&!run_ending){
        for(int j=0;j<n;j++)hide(btn(j));
        return;
    }
    // Death Road Together: NEW UPDATE (a newer release on GitHub), its own button in the title's bottom-right
    // corner, pulsing gold, only while an update is waiting (and never for a guest on the road)
    {
        const bool guest_road=lobby_id&&!hosting&&party_active;
        auto update_button=title_control((void*)update::clicked);
        if(update::available()&&!update_button&&*(int*)0x6ca2e0<287)update_button=action_button("NEW UPDATE",update::clicked);
        if(update_button){
            if(update::available()&&!guest_road){
                show(update_button,.912f,.963f,.15f,.045f);
                float t=float(GetTickCount64()%1400)/1400.f,k=.5f-.5f*std::cos(t*6.2831853f);
                float *face=(float*)(update_button+0x30),*shade=(float*)(update_button+0x40);
                static float base_face[3],base_shade[3];static bool saved;
                if(!saved){memcpy(base_face,face,12);memcpy(base_shade,shade,12);saved=true;}
                const float gold[3]={1.f,.72f,.16f};
                for(int c=0;c<3;c++){face[c]=base_face[c]+(gold[c]-base_face[c])*k*.75f;shade[c]=base_shade[c]+(gold[c]*.55f-base_shade[c])*k*.75f;}
            }else hide(update_button);
        }
    }
    const bool ls_lobby=ls_online&&lobby_id&&!party_active;
    uint8_t *every[]={title_control((void*)invite),title_control((void*)toggle),title_control((void*)ready_up),title_control((void*)leave_lobby)};
    for(auto b:every)if(b)hide(b);
    uint8_t *actions[4];int count=0;
    actions[count++]=every[0];
    if(!(ls_lobby&&!hosting))actions[count++]=every[1]; // (a lockstep guest's ready is READY UP)
    if(ls_lobby&&every[2])actions[count++]=every[2];
    if(lobby_id)actions[count++]=every[3];
    float offset=0;
    while(offset<.72f&&!free_area(.5f,.18475f+offset,3*lobby_column_pitch+lobby_column_width,.21f))offset+=.035f;
    bool full=offset<.72f;
    for(int j=0;j<8;j++)if(auto b=title_control((void*)card,j)){
        if(full)show(b,lobby_column_center(j%4,4),(j<4?.18425f:.102f)+offset,lobby_column_width,j<4?.10f:.044f);
        else hide(b);
    }
    constexpr float action_height=.045f;
    float action_y=.267f+offset;
    bool row_fits=full;
    if(!row_fits){
        const float row_width=(count-1)*lobby_column_pitch+lobby_column_width;
        for(int r=0;r<18;r++){
            action_y=.04f+r*.054f;
            if(free_area(.5f,action_y,row_width,action_height,nullptr,nullptr,true)){
                row_fits=true;break;
            }
        }
    }
    for(int i=0;i<count;i++){
        if(row_fits)show(actions[i],lobby_column_center(i,count),action_y,lobby_column_width,action_height);
        else place_free(actions[i]);
    }
    if(!extra_in_menu)place_free(extra);
    layout_kick(full,offset);
}
#include "title_check.h"
static void party_frame(){
    static uint64_t sample_time;
    if(run_setup.prepared&&run_setup.lobby!=lobby_id)restore_run_setup();
    if(edit_pending>=0&&at_title()){
        if(!editable(edit_pending)){edit_pending=-1;return;}
        clean_title_history();
        FN(0x4756e0,void,void)();
        if(state()==0x4d1270)load_lobby_draft();
        return;
    }
    if(edit_pending>=0&&state()==0x4d1270)load_lobby_draft();
    if(!at_title()){
        if(party_active)left_title=true;
        if(hosting&&party_active&&GetTickCount64()-sample_time>1000){sample_time=GetTickCount64();eval_local("dr-sample-unlocks");}
        return;
    }
    restore_run_setup();
    in_lobby_picker=false;mode_page_open=false;
    if(hosting&&setup_announced&&!party_active&&state()==0x4d147c){setup_announced=false;uint8_t back=0;broadcast(Type::Activity,&back,1);} // backed out
    if(party_active&&left_title&&(!lobby_id||hosting)){if(hosting)eval_local("dr-sample-unlocks");party_active=town_session=in_shared_run=left_title=false;reset_run_navigation();
        if(hosting){uint8_t end=0;broadcast(Type::Activity,&end,1);
            for(int i=0;i<3;i++)if(!peers[i].connection)seats[i+1]={};
            if(recovery_lobby&&open_lobby)p_SteamAPI_ISteamMatchmaking_SetLobbyType(matchmaking,lobby_id,k_ELobbyTypeFriendsOnly);
            recovery_lobby=false;memset(skipped_members,0,sizeof(skipped_members));push_roster();joinable(true);}}
    if(!party_active)memset(progress_baseline,-1,sizeof(progress_baseline));
    static bool library_loaded;if(!library_loaded){library_loaded=true;eval_local("gstats{ load } filesave{ load-custchars }");}
    title_layout();
    if(!party_active&&(!lobby_id||hosting)){
        bool changed=false;
        for(int i=0;i<4;i++)if(occupied(i)&&!seats[i].character.name[0]){seats[i].character=roll();changed=seats[i].character.name[0]!=0||changed;}
        if(changed&&hosting)push_roster();
    }
    if(picker_pending>=0){
        int seat=picker_pending;picker_pending=-1;
        if(editable(seat)){
            clean_title_history();
            in_lobby_picker=true;selected_seat=seat;eval_local("dr-party-picker");
            return;
        }
    }
    static uint64_t refresh;uint64_t now=GetTickCount64();if(now-refresh<100)return;refresh=now;
    for(int i=0;i<4;i++){
        char nick[20];portable_text(nick,sizeof(nick),occupied(i)?persona(seats[i].id):is_bot(i)?"BOT":"EMPTY");
        snprintf(name_labels[i],sizeof(name_labels[i]),"%s %d  %.15s",i?"BUDDY":"LEADER",i+1,nick);
        snprintf(character_labels[i],sizeof(character_labels[i]),"%.17s",seats[i].character.name[0]?seats[i].character.name:
                 i&&!occupied(i)&&(!lobby_id||hosting)?"+ ADD BOT":"?");
        uppercase_title_label(name_labels[i]);
        uppercase_title_label(character_labels[i]);
    }
    if(auto b=title_control((void*)invite)){
        if(guest_on_road&&!hosting){
            *(const char**)(b+0xc8)=road_state==RoadPaused?"RESUME ROAD":"PAUSE ROAD";
            b[0xbe]=road_state==RoadUnavailable;
        }else{ // (only the host can let someone in: a guest's pick from the friend list would do nothing)
            const bool guest=lobby_id&&!hosting;*(const char**)(b+0xc8)=guest?"HOST INVITES":"INVITE FRIENDS";b[0xbe]=guest;}
    }
    if(auto b=title_control((void*)ready_up)){
        int k=hosting?0:lsnet::my_seat();
        // (a guest who came in while the others are on a run joins at its next stop by itself: nothing to ready up for)
        const bool joining=!hosting&&lsnet::host_in_run;
        *(const char**)(b+0xc8)=joining?"JOINING SOON":k>=0&&(lsnet::ready_mask&(1u<<k))?"READY!":"READY UP";
        b[0xbe]=joining||(hosting&&lsnet::mode<0); // (the host picks the mode first)
    }
    if(auto b=title_control((void*)toggle)){
        // (a guest who came in while the others are on a run joins at its next stop by itself: nothing to ready up for)
        const bool joining=!guest_on_road&&ls_online&&lobby_id&&!hosting&&lsnet::host_in_run;
        *(const char**)(b+0xc8)=guest_on_road?"ROAD ROSTER":joining?"JOINING SOON":lobby_id&&!hosting?(ls_online?(lsnet::my_seat()>0&&(lsnet::ready_mask&(1u<<lsnet::my_seat()))?"READY!":"READY UP"):"GUEST"):open_lobby?"OPEN LOBBY: ON":"OPEN LOBBY: OFF";
        b[0xbe]=joining;
    }
}

