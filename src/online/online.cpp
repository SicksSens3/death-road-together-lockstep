/* Steam lobby and host-authoritative co-op for the isolated online runtime. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <GL/gl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "steam_api_common.h"
#include "isteamnetworkingsockets.h"
#include "isteamnetworkingutils.h"
#include "isteammatchmaking.h"
#include "isteamfriends.h"
#include <vector>
#include <algorithm>
#include "protocol.h"
#include "light_governor.h"
#include "local_presentation.h"
#include "content.h"
#include "hiccup.h"
static uint8_t dr_content_fingerprint[32];
static char dr_content_fingerprint_hex[65];
static drnet::ContentCatalog content_catalog;
static bool load_content_catalog(const char *game){
    char path[MAX_PATH];
    if(snprintf(path,sizeof(path),"%s\\online-content.dat",game)>=int(sizeof(path)))return false;
    FILE *file=fopen(path,"rb");if(!file)return false;
    uint8_t bytes[drnet::ContentBytes+1];size_t size=fread(bytes,1,sizeof(bytes),file);
    bool ok=!ferror(file)&&content_catalog.load(bytes,size);fclose(file);return ok;
}
static bool load_fingerprint(){
    const char *value=getenv("DRTC_ONLINE_FINGERPRINT");
    if(!value||strlen(value)!=64)return false;
    for(size_t i=0;i<64;i++){
        const char *digits="0123456789abcdef";
        const char *digit=strchr(digits,value[i]);
        if(!digit)return false;
        if(i%2)dr_content_fingerprint[i/2]|=uint8_t(digit-digits);
        else dr_content_fingerprint[i/2]=uint8_t((digit-digits)<<4);
    }
    memcpy(dr_content_fingerprint_hex,value,65);
    return true;
}

using drnet::Type;
static HMODULE api;
static void *client,*user,*matchmaking,*friends_api,*utils;
static ISteamNetworkingSockets *sockets;
static ISteamNetworkingUtils *netutils;
static DWORD main_thread;
static uint64_t self_id,lobby_id,host_id;
static HSteamListenSocket listener;
struct Peer {
    HSteamNetConnection connection{};
    uint64_t peer_id{},connected_at{},last_message{},last_ping{};
    drnet::Session session{};
    drlocal::PingColor ping_color=drlocal::PingColor::Unknown;
    int ping_ms=-1;
    uint64_t ping_sample_at=0;
    drmission::PatchSlot patch_slot{};
    drmission::RoomPatch pending_patch{};
    uint64_t proof_until=0,patch_window=0;
    unsigned patch_records=0;
    bool patch_lane=false;
    drlight::Governor light_governor{};
    drmission::TerrainOut terrain_out{};       // host: location terrain still to stream to this guest (Protocol 27)
    drnet::DoorProof door_proof{};             // host: the newest room published for this guest, for its cache
    uint64_t door_proof_until=0;
    uint8_t door_proof_room=0;
    drnet::Rate rate{};
    drmission::Input input{};
    drmission::HostInputLatch latch{};
    drnet::InputRate input_rate{};             // host: unreliable MissionInput limit
    drmission::InputCounters input_counters{}; // host: baselines of this guest's running totals
    drmission::GuestInputCounters guest_input{}; // guest (peers[0]): running totals sent to the host
    uint64_t input_sent_us{};                  // guest: last MissionInput send
    uint8_t eval_attack_seq{},last_attack_ack{},pending_attack_ticks{};
    bool last_attack_accepted{};
    uint16_t eval_prev_258{};
    int eval_prev_22c{};
    uint32_t soft_dropped_inputs{};
    uint64_t last_switch_at{},last_weapon_at{};
    uint64_t input_at{},world_window{},last_applied{};
    unsigned world_packets{},light_packets{};
    uint64_t light_window{};
    uint32_t input_barrier{},scene_probe{};
    uint32_t direction_sequence{},applied_direction{};
    uint32_t input_useq{},applied_input{};     // host: newest accepted / newest applied MissionInput counter
    uint32_t input_ticks{};                    // host: native input ticks run for this guest's survivor
    drmission::ReliableBacklog backlog{};      // host: reliable bytes sent this guest, for the backlog age
    drmission::SeatSceneClock scene_clock{};
    drmission::HiccupGate hiccup{};            // host: scene deltas stopped while this guest's backlog drains
    drmission::InputAge input_age{};           // host: lateness of this guest's input packets
    drmission::DoorVisit door_visit{};
    drmission::DoorIntent pending_door{};
    uint32_t door_ack{};
    drmission::DoorTap door_tap{};             // host: a replaced door packet that still drives one tick
    uint64_t input_rx_ms{};                    // host: arrival of the newest accepted MissionInput
    uint64_t scene_probe_at{};
    bool repairing_scene{};
    uint32_t mission_epoch{};
    bool has_view{};int last_living=-1;
    drvote::Rules last_rules{};
    drmission::CrewEntry last_crew[8]{};
};
static Peer peers[3];
static drnet::Seat seats[4];
static bool guest_on_road, in_shared_run, left_title;
// Death Road Together: the host is in the game's own start menus (activity 6); guests wait on the title and may
// pick their character. setup_announced: the host told guests so.
static bool host_setting_up, setup_announced;
static drnet::Character guest_draft;
static bool game_mode, open_lobby, want_open, invite_after_create, party_active, town_session;
static bool access_valid;
static uint64_t approved_host, accepted_lobby, owner_from_invite;
static void pump_invite();
static bool invite_notice;
static void show_invite_status(const char *);
static void set_join_notice(const char *message);
static void join_notice_label();
static bool preview_busy();
static int selected_seat;
static unsigned run_ending,shown_ending;
static bool return_requested,quit_requested;
static bool receive_activity(unsigned);
static bool receive_return(unsigned);
// Published only while the native campaign is driving or its road menu is open.
enum RoadState:uint8_t {RoadUnavailable,RoadDriving,RoadPaused};
static RoadState road_state=RoadUnavailable;
static bool road_pause_key();
static bool receive_road_pause(unsigned);
static bool receive_road_hud(const drnet::Packet &p);
static void update_online_ui();
static void update_tick();
static void version_label();
static void lobby_tag(uint8_t *card,int seat);static void lobby_border(uint8_t *card,int seat);
static void setup_waiting_label();
namespace text_size {static void menu_button_gaps();}
namespace mission { static void clear_followers(); static uint64_t monotonic_us(); }
static void reset_run_navigation(){road_state=RoadUnavailable;mission::clear_followers();run_ending=shown_ending=0;return_requested=quit_requested=false;}
static uint64_t last_poll;
static bool engine_valid(const drnet::Character &c);
static void party_frame();
static void open_friend_picker();
static void open_invites();
static void push_roster();
static bool receive_rare(const drnet::Character &c);
static bool mission_receive(Peer &,const drnet::Packet &,bool soft_dropped=false);
static void mission_tick();
static void mission_reset();
static bool mission_install();
static void mission_character(int,int);
static void resume_saved_run(const char *);
static const char *saved_owner(int);
static bool mission_owned(int);
static int vote_setting(int,int);
static const char *vote_setting_text();
static int guest_rule(int);
static const char *road_crew_name(int);
static void refresh_road_roster(bool close);
static void preview_join(uint64_t);
static void preview_tick();
static void clear_preview();
static void finish_join();
static bool preview_matches(uint64_t);
static bool publish_shop();
static void progression_tick();
static bool shared_progress(const drnet::Packet &);
static void extract_survivor(int);
static unsigned living_seats();
static void seat_tick();

static void vote_tick();
static bool vote_receive(Peer &,const drnet::Packet &);
static void vote_reset();
static void dismiss_local_panel();
static bool vote_showing();
static bool mission_cycle_key();
static void received_award(unsigned key,unsigned amount);
static void clear_party(){memset(seats,0,sizeof(seats));seats[0].id=self_id;guest_on_road=in_shared_run=left_title=host_setting_up=setup_announced=false;guest_draft={};party_active=town_session=false;selected_seat=0;}
static Peer *by_handle(HSteamNetConnection h){for(auto &p:peers)if(h&&p.connection==h)return &p;return nullptr;}
static Peer *by_id(uint64_t id){for(auto &p:peers)if(id&&p.peer_id==id)return &p;return nullptr;}
static Peer *unused(){for(auto &p:peers)if(!p.connection)return &p;return nullptr;}
static SteamAPICall_t pending_call;
static int pending_kind,command;
static bool hosting,started,available,net_debug_overlay;
// Lockstep is how this mod plays online (DRTC_HOST_STREAM=1: the main mod's host streaming instead, for comparison)
static const bool ls_online=!getenv("DRTC_HOST_STREAM");
// lockstep guest: when its connection to the host dropped (0: it didn't). It stays in the Steam lobby and connects
// again (ls_net.h); the run, if it went on, takes it back at its next stop on the road
static uint64_t ls_reconnect_from;
static bool private_lobby_created,private_listener_created;
static drnet::Access access;

static uint32_t pings_received;
static int auth_status,relay_status;
static char status_text[256]="Not initialized",game_dir[MAX_PATH],config_dir[MAX_PATH],save_dir[MAX_PATH],config_path[MAX_PATH];
template<class T> static T resolve(HMODULE module,const char *name){
    FARPROC symbol=GetProcAddress(module,name);T result;
    static_assert(sizeof(result)==sizeof(symbol),"Function pointer size");
    memcpy(&result,&symbol,sizeof(result));return result;
}

// Use the existing DLL's flat C entry points for legacy utility interfaces.
// This avoids CSteamID-by-value C++ ABI differences with a MinGW-built addon.
#define API(ret,name,...) static ret (__cdecl *p_##name)(__VA_ARGS__)
API(void*,SteamClient);
API(int,SteamAPI_GetHSteamUser);API(int,SteamAPI_GetHSteamPipe);
API(void,SteamAPI_RunCallbacks);
API(void*,SteamAPI_ISteamClient_GetISteamUser,void*,int,int,const char*);
API(void*,SteamAPI_ISteamClient_GetISteamFriends,void*,int,int,const char*);
API(void*,SteamAPI_ISteamClient_GetISteamMatchmaking,void*,int,int,const char*);
API(void*,SteamAPI_ISteamClient_GetISteamUtils,void*,int,const char*);
API(void*,SteamAPI_ISteamClient_GetISteamGenericInterface,void*,int,int,const char*);
API(bool,SteamAPI_ISteamUser_BLoggedOn,void*);
API(uint64_t,SteamAPI_ISteamUser_GetSteamID,void*);
API(uint32_t,SteamAPI_ISteamUtils_GetAppID,void*);
API(bool,SteamAPI_ISteamUtils_IsAPICallCompleted,void*,uint64_t,bool*);
API(bool,SteamAPI_ISteamUtils_GetAPICallResult,void*,uint64_t,void*,int,int,bool*);
API(uint64_t,SteamAPI_ISteamMatchmaking_CreateLobby,void*,int,int);
API(bool,SteamAPI_ISteamMatchmaking_RequestLobbyData,void*,uint64_t);
API(uint64_t,SteamAPI_ISteamMatchmaking_JoinLobby,void*,uint64_t);
API(void,SteamAPI_ISteamMatchmaking_LeaveLobby,void*,uint64_t);
API(uint64_t,SteamAPI_ISteamMatchmaking_GetLobbyOwner,void*,uint64_t);
API(int,SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit,void*,uint64_t);
API(int,SteamAPI_ISteamMatchmaking_GetNumLobbyMembers,void*,uint64_t);
API(uint64_t,SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex,void*,uint64_t,int);
API(bool,SteamAPI_ISteamMatchmaking_SetLobbyData,void*,uint64_t,const char*,const char*);
API(const char*,SteamAPI_ISteamMatchmaking_GetLobbyData,void*,uint64_t,const char*);
API(bool,SteamAPI_ISteamMatchmaking_SetLobbyType,void*,uint64_t,int);
API(const char*,SteamAPI_ISteamFriends_GetFriendPersonaName,void*,uint64_t);
API(const char*,SteamAPI_ISteamFriends_GetPersonaName,void*);
API(bool,SteamAPI_ISteamFriends_GetFriendGamePlayed,void*,uint64_t,FriendGameInfo_t*);
API(int,SteamAPI_ISteamFriends_GetFriendCount,void*,int);
API(uint64_t,SteamAPI_ISteamFriends_GetFriendByIndex,void*,int,int);
API(bool,SteamAPI_ISteamMatchmaking_InviteUserToLobby,void*,uint64_t,uint64_t);
API(void,SteamAPI_RegisterCallback,CCallbackBase*,int);
API(bool,SteamAPI_ISteamMatchmaking_SetLobbyJoinable,void*,uint64_t,bool);
API(int,SteamAPI_ISteamFriends_GetFriendRelationship,void*,uint64_t);
API(void,SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog,void*,uint64_t);
API(bool,SteamAPI_ISteamUtils_IsOverlayEnabled,void*);
// the lobby the host opened Steam's own invite dialog for: the friends picked there (Steam lets only invited people
// into a private lobby) are let in like the ones picked in our list
static uint64_t steam_dialog_lobby;
static bool joinable(bool value){
    return p_SteamAPI_ISteamMatchmaking_SetLobbyJoinable(matchmaking,lobby_id,value);
}


static void log_line(const char *text){
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\online.log",save_dir);
    FILE *f=fopen(path,"a");if(f){fprintf(f,"%llu %s\n",(unsigned long long)GetTickCount64(),text);fclose(f);}
}
#include "lockstep.h"
// Lockstep experiment (tests only, DRTC_LS_EXPERIMENT=ms, DRTC_LS_FIXTURE=folder with 0.save/0.slot): at that
// time after the first tick, copy the run save into the profile, start the virtual clock with a fixed RNG, and
// load it; then log the state hash every 60 frames. Two copies with different title histories must log the same.
extern "C" void dr_mouse_lockstep(void);
static lockstep::Bot ls_bot;
// TEST ONLY (DRTC_LS_RNGTRACE=a-b, frames since the sync): a hardware write watch on the game's RNG state, on every
// thread, logging which code advanced it (the RNG function and the first return addresses on the stack) to
// rngtrace.txt. Two copies' traces show which caller ran a different number of times.
struct RngHit{uint32_t frame,tid,eip,c[3];};
static RngHit ls_rng_hits[1<<16];static volatile LONG ls_rng_count;static unsigned ls_rng_from=1,ls_rng_to=0;static uint32_t ls_break;
static LONG CALLBACK ls_rng_veh(EXCEPTION_POINTERS *e){
    if(e->ExceptionRecord->ExceptionCode!=EXCEPTION_SINGLE_STEP)return EXCEPTION_CONTINUE_SEARCH;
    if(e->ContextRecord->Dr6&2){ // DR1: an execute breakpoint (DRTC_LS_BREAK=address): log who called it
        e->ContextRecord->Dr6=0;e->ContextRecord->EFlags|=0x10000; // resume flag: run the instruction this time
        auto sp=(const uint32_t*)uintptr_t(e->ContextRecord->Esp);char line[200];int n=snprintf(line,sizeof(line),"lockstep: brk f %u eax %x:",lockstep::clock_state.frame,e->ContextRecord->Eax);
        for(int k=0,c=0;k<200&&c<8&&n<190;k++){uint32_t v=sp[k];if(v>0x401005&&v<0x4d0000&&*(const uint8_t*)uintptr_t(v-5)==0xE8){n+=snprintf(line+n,sizeof(line)-n," %x",v);c++;}}
        log_line(line);return EXCEPTION_CONTINUE_EXECUTION;
    }
    if(!(e->ContextRecord->Dr6&1))return EXCEPTION_CONTINUE_SEARCH;
    e->ContextRecord->Dr6=0;
    uint32_t f=lockstep::clock_state.frame;
    if(lockstep::clock_state.active&&!lockstep::in_render&&f>=ls_rng_from&&f<=ls_rng_to){
        LONG i=InterlockedIncrement(&ls_rng_count)-1;
        if(i<LONG(sizeof(ls_rng_hits)/sizeof(*ls_rng_hits))){
            RngHit &h=ls_rng_hits[i];h={f,GetCurrentThreadId(),uint32_t(e->ContextRecord->Eip),{0,0,0}};
            auto sp=(const uint32_t*)uintptr_t(e->ContextRecord->Esp);int n=0;
            for(int k=0;k<96&&n<3;k++){uint32_t v=sp[k];if(v>0x401005&&v<0x4d0000&&*(const uint8_t*)uintptr_t(v-5)==0xE8)h.c[n++]=v;}
        }
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI ls_rng_arm_thread(void *){
    DWORD me=GetCurrentThreadId(),pid=GetCurrentProcessId();int armed=0;
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);THREADENTRY32 te{sizeof(te)};
    for(BOOL ok=Thread32First(snap,&te);ok;ok=Thread32Next(snap,&te)){
        if(te.th32OwnerProcessID!=pid||te.th32ThreadID==me)continue;
        HANDLE t=OpenThread(THREAD_ALL_ACCESS,FALSE,te.th32ThreadID);if(!t)continue;
        SuspendThread(t);CONTEXT c{};c.ContextFlags=CONTEXT_DEBUG_REGISTERS;
        if(GetThreadContext(t,&c)){
            if(ls_rng_to){c.Dr0=lockstep::RngState;c.Dr7=(c.Dr7&~0xF0003u)|1u|(1u<<16)|(3u<<18);} // DR0: write, 4 bytes
            if(ls_break){c.Dr1=ls_break;c.Dr7=(c.Dr7&~0xF0000Cu)|4u;}                          // DR1: execute
            if(SetThreadContext(t,&c))armed++;}
        ResumeThread(t);CloseHandle(t);
    }
    CloseHandle(snap);
    char line[96];snprintf(line,sizeof(line),"lockstep: rng trace armed on %d threads, frames %u-%u",armed,ls_rng_from,ls_rng_to);log_line(line);
    return 0;
}
static void ls_event_trace(const uint8_t *ev,bool ours){
    static unsigned from=1,to=0;static bool read;
    if(!read){read=true;if(const char *w=getenv("DRTC_LS_EVTRACE"))sscanf(w,"%u-%u",&from,&to);}
    uint32_t f=lockstep::clock_state.frame;if(f<from||f>to)return;
    uint32_t w[6];memcpy(w,ev,sizeof(w));
    char line[160];snprintf(line,sizeof(line),"lockstep: ev f %u %s %x %x %x %x %x %x",f,ours?"ours":"real",w[0],w[2],w[3],w[4],w[5],*(const uint32_t*)(ev+24));log_line(line);
}
// The game catches its own crashes (signal handlers: "DEATH ERROR xN: RISKY CODE" is SIGSEGV, "BAD AT MATH" SIGFPE)
// and goes back to the title, so nothing says where. The first few in the game's code or ours are logged here (where,
// what it touched, the frame, the game's callers on the stack); then the game handles them as before.
static LONG CALLBACK ls_crash_veh(EXCEPTION_POINTERS *e){
    const auto *r=e->ExceptionRecord;const DWORD code=r->ExceptionCode;
    if(code!=EXCEPTION_ACCESS_VIOLATION&&code!=EXCEPTION_INT_DIVIDE_BY_ZERO&&code!=EXCEPTION_ILLEGAL_INSTRUCTION)return EXCEPTION_CONTINUE_SEARCH;
    const uint32_t eip=uint32_t(e->ContextRecord->Eip);HMODULE ours=nullptr,at=nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)&ls_crash_veh,&ours);
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)uintptr_t(eip),&at);
    const bool game=eip>=0x401000&&eip<0x4d0000;if(!game&&(!at||at!=ours))return EXCEPTION_CONTINUE_SEARCH;
    static volatile LONG logged;if(InterlockedIncrement(&logged)>4)return EXCEPTION_CONTINUE_SEARCH;
    const char *what=code==EXCEPTION_ACCESS_VIOLATION?"access violation":code==EXCEPTION_INT_DIVIDE_BY_ZERO?"divide by zero":"illegal instruction";
    const unsigned long kind=r->NumberParameters>=2?(unsigned long)r->ExceptionInformation[0]:0,addr=r->NumberParameters>=2?(unsigned long)r->ExceptionInformation[1]:0;
    char line[400];int n=snprintf(line,sizeof(line),"crash: frame %u%s: %s at %s%08x (%s %08lx) eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx, game callers",
        lockstep::clock_state.frame,lockstep::in_render?" (drawing)":"",what,game?"":"dr_online+",game?eip:uint32_t(eip-uint32_t(uintptr_t(ours))),
        kind==1?"writing":kind==8?"running":"reading",addr,(unsigned long)e->ContextRecord->Eax,(unsigned long)e->ContextRecord->Ebx,(unsigned long)e->ContextRecord->Ecx,
        (unsigned long)e->ContextRecord->Edx,(unsigned long)e->ContextRecord->Esi,(unsigned long)e->ContextRecord->Edi);
    auto sp=(const uint32_t*)uintptr_t(e->ContextRecord->Esp);
    for(int k=0,c=0;k<256&&c<10&&n<380;k++){uint32_t v=sp[k];if(v>0x401005&&v<0x4d0000&&*(const uint8_t*)uintptr_t(v-5)==0xE8){n+=snprintf(line+n,sizeof(line)-n," %x",v);c++;}}
    log_line(line);
    return EXCEPTION_CONTINUE_SEARCH;
}
// Every change of the game's screen (_state_switch: pushes, pops, popups, switches) in lockstep is logged with the
// frame and the game's callers: every copy must change screens at the same frames, so when a split shows nothing
// else different, the logs say which code changed the screen on which copy.
static void __cdecl ls_state_switch(void *to){
    if(lockstep::clock_state.active){
        char line[300];int n=snprintf(line,sizeof(line),"lockstep state: frame %u%s: %x -> %x (popup %x), game callers",lockstep::clock_state.frame,
            lockstep::in_render?" (drawing)":"",*(volatile uint32_t*)0x4d1038,uint32_t(uintptr_t(to)),*(volatile uint32_t*)0x87b164);
        auto sp=(const uint32_t*)__builtin_frame_address(0);
        for(int k=0,c=0;k<160&&c<8&&n<280;k++){uint32_t v=sp[k];if(v>0x401005&&v<0x4d0000&&*(const uint8_t*)uintptr_t(v-5)==0xE8){n+=snprintf(line+n,sizeof(line)-n," %x",v);c++;}}
        log_line(line);
    }
    ((void(__cdecl*)(void*))uintptr_t(0x406a00))(to);
}
static void ls_state_log_install(){
    int done=0;
    for(uint32_t site:{0x41bbceu,0x43e1edu,0x46d807u,0x46dae2u,0x4747cau,0x475d47u,0x479cd6u}){
        auto p=(uint8_t*)uintptr_t(site);int32_t rel;memcpy(&rel,p+1,4);
        if((p[0]!=0xE8&&p[0]!=0xE9)||site+5+rel!=0x406a00u)continue;
        DWORD old;if(!VirtualProtect(p,5,PAGE_EXECUTE_READWRITE,&old))continue;
        rel=int32_t(uint32_t(uintptr_t(&ls_state_switch))-(site+5));memcpy(p+1,&rel,4);
        VirtualProtect(p,5,old,&old);FlushInstructionCache(GetCurrentProcess(),p,5);done++;
    }
    char line[80];snprintf(line,sizeof(line),"lockstep state: %d of 7 screen changes logged",done);log_line(line);
}
static void ls_rng_trace_start(){
    static bool crash_log;if(!crash_log){crash_log=true;AddVectoredExceptionHandler(1,ls_crash_veh);ls_state_log_install();}
    const char *w=getenv("DRTC_LS_RNGTRACE");if(w)sscanf(w,"%u-%u",&ls_rng_from,&ls_rng_to);
    if(const char *b=getenv("DRTC_LS_BREAK"))ls_break=uint32_t(strtoul(b,nullptr,16));
    if(!ls_rng_to&&!ls_break)return;
    AddVectoredExceptionHandler(1,ls_rng_veh);
    HANDLE t=CreateThread(nullptr,0,ls_rng_arm_thread,nullptr,0,nullptr);if(t){WaitForSingleObject(t,INFINITE);CloseHandle(t);}
}
static void ls_rng_trace_flush(){
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\rngtrace.txt",save_dir);FILE *f=fopen(path,"w");if(!f)return;
    LONG n=ls_rng_count;if(n>LONG(sizeof(ls_rng_hits)/sizeof(*ls_rng_hits)))n=sizeof(ls_rng_hits)/sizeof(*ls_rng_hits);
    for(LONG i=0;i<n;i++){auto &h=ls_rng_hits[i];fprintf(f,"%u %s%x %x %x %x\n",h.frame,h.tid==lockstep::clock_state.main_thread?"":"T! ",h.eip,h.c[0],h.c[1],h.c[2]);}
    fclose(f);
}
static bool ls_net_mode;
static int ls_run_number; // (TEST ONLY: dump file names) the shared runs started so far
static void ls_experiment_frame(uint32_t frame){
    // the next frame's pads: a seeded bot on pad 0 (the same on every copy), the others neutral
    if(!ls_net_mode)lockstep::set_pad(0,ls_bot.step(),lockstep::virtual_ms());
    static unsigned from=0,to=240;static bool read;
    if(!read){read=true;if(const char *w=getenv("DRTC_LS_FRAMES"))sscanf(w,"%u-%u",&from,&to);}
    if(frame>=from&&frame<=to){ // frame by frame (DRTC_LS_FRAMES=a-b, default 0-240): where two copies first differ
        int st=((int(__cdecl*)())(uintptr_t)0x4069e0)();
        uint32_t hr;unsigned hl;uint64_t hh=lockstep::state_hash(&hr,&hl);
        char line[240];snprintf(line,sizeof(line),"lockstep: f %u h %016llx n %u rng %08x grng %08x mt %u st %x/%d cursor %d pick %d pad0 %d,%d %x",frame,(unsigned long long)hh,hl,*(volatile uint32_t*)lockstep::RngState,*(volatile uint32_t*)0x9d6284,*(volatile uint32_t*)0x530320,st,*(volatile int*)0x530320-*(volatile int*)0x86ca74,
            *(volatile int*)0x962a3c,*(volatile int*)0x962a44,lockstep::pads[0].axes[0],lockstep::pads[0].axes[1],lockstep::pads[0].buttons);log_line(line);
        if(getenv("DRTC_LS_BUTTONS")){ // TEST ONLY: the native buttons on screen (label, handler, state bytes)
            int n=*(volatile int*)0x6ca2e0;char b[600];int k=snprintf(b,sizeof(b),"lockstep: f %u text %d/%d %d %d pad1 %d,%d %x btns %d:",frame,*(volatile int*)0x962848,*(volatile int*)0x96284c,*(volatile int*)0xa11644,*(volatile int*)0x962a40,lockstep::pads[1].axes[0],lockstep::pads[1].axes[1],lockstep::pads[1].buttons,n);
            for(int i=0;i<n&&i<12&&k<560;i++){auto p=(const uint8_t*)0x6ca300+0x150*i;const char *l=*(const char*const*)(p+0xc8);
                k+=snprintf(b+k,sizeof(b)-k," [%.14s %x %02x%02x%02x%02x]",l&&uintptr_t(l)>0x10000?l:"-",*(const uint32_t*)(p+0xe0),p[0xbc],p[0xbd],p[0xbe],p[0xbf]);}
            log_line(b);
        }
    }
    if(frame==600)for(unsigned id=0;id<6;id++){
        auto t=(const uint8_t*)(lockstep::Things+id*lockstep::ThingSize);char line[200];
        snprintf(line,sizeof(line),"lockstep: thing %u: %02x %02x %02x %02x %02x %02x %02x %02x pos %.1f,%.1f",id,t[0],t[1],t[2],t[3],t[4],t[5],t[6],t[7],*(const float*)(t+0x2c),*(const float*)(t+0x30));log_line(line);
    }
    if(ls_rng_to&&frame==ls_rng_to+1)ls_rng_trace_flush();
    // TEST ONLY (DRTC_LS_DUMP=f1,f2,...): the game's globals (.data and .bss) at those frames, to diff two copies
    static unsigned dump_at[8];static int dumps=-1;
    if(dumps<0){dumps=0;if(const char *w=getenv("DRTC_LS_DUMP"))for(const char *p=w;*p&&dumps<8;){dump_at[dumps++]=unsigned(strtoul(p,(char**)&p,10));if(*p==',')p++;else break;}}
    for(int i=0;i<dumps;i++)if(dump_at[i]==frame){
        char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\dump_r%d_%u.bin",save_dir,ls_run_number,frame);
        if(FILE *f=fopen(path,"wb")){fwrite((const void*)uintptr_t(0x4d1000),1,0x638,f);fwrite((const void*)uintptr_t(0x50c000),1,0x53525c,f);fclose(f);}
    }
    if(frame%60)return;
    uint32_t rng;unsigned live;uint64_t h=lockstep::state_hash(&rng,&live);
    char t[160];snprintf(t,sizeof(t),"lockstep: frame %u hash %016llx rng %08x things %u",frame,(unsigned long long)h,rng,live);log_line(t);
}
// The sync point: a native the load handler calls right before the save loads, the same step of the same frame on
// every copy. It pins the RNG and starts the virtual clock. (The VM is rebuilt when a run starts or continues, so the
// redirect is made again after each rebuild: bind_online_vm calls ls_bind_sync.)
static bool ls_sync_armed,ls_sync_new; // ls_sync_new: the sync goes in the new-session handler (a new run), not the load
static bool ls_net_loading();static void ls_net_frame_hook(uint32_t);static void ls_net_begin();
static void ls_input_enter(); // ls_input.h
static void ls_sync_native(void *){
    if(!ls_sync_armed)return;
    ls_sync_armed=false;
    ++ls_run_number;
    ls_bot.rng=0x9E3779B97F4A7C15ull*7|1;
    lockstep::frame_end_hook=ls_net_loading()?ls_net_frame_hook:ls_experiment_frame;
    lockstep::start_clock(1700000000,12345,0x5eed); // (the host's values, once they come over the network)
    dr_mouse_lockstep();
    ls_input_enter();
    ls_rng_trace_start();
    lockstep::event_trace=ls_event_trace;
    if(ls_net_loading())ls_net_begin();
    log_line(ls_sync_new?"lockstep: sync: clock started in the new-session handler":"lockstep: sync: clock started in the load handler");
}
static bool ls_init_pin(){return ls_sync_armed;}
static void ls_bind_sync(){
    if(!ls_sync_armed)return;
    void *vm=(void*)0xa3fb20;
    ((void*(__cdecl*)(void*,const char*,void*,int))(uintptr_t)0x4242a0)(vm,"dr-ls-sync",(void*)ls_sync_native,0);
    auto find=(void*(__cdecl*)(void*,const char*))(uintptr_t)0x4252c0;
    if(ls_sync_new){ // wrap whatever starts a new session now (cheats.df wraps it too), once per VM
        if(!find(vm,"dr-ls-new"))((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)("' main-event-new-session >body @ constant dr-ls-new-original : dr-ls-new dr-ls-sync dr-ls-new-original execute ; ' dr-ls-new to main-event-new-session");
        char t[120];snprintf(t,sizeof(t),"lockstep: sync bound to the new session (dr-ls-new %p)",find(vm,"dr-ls-new"));log_line(t);return;
    }
    ((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)(": dr-ls-load dr-ls-sync filesave{ game-load-continue } ; ' dr-ls-load to main-event-do-load");
    char t[160];snprintf(t,sizeof(t),"lockstep: sync bound (dr-ls-sync %p, dr-ls-load %p, game-load-continue %p)",find(vm,"dr-ls-sync"),find(vm,"dr-ls-load"),find(vm,"game-load-continue"));log_line(t);
}
static void ls_log_thunks(const char *when){
    static const struct {const char *name;uintptr_t at;} thunks[]={{"SwapWindow",0x4c8038},{"GetTicks",0},{"PollEvent",0}};
    for(auto &t:thunks){
        uintptr_t a=t.at;if(!a)continue;
        const uint8_t *b=(const uint8_t*)a;char where[160];
        uintptr_t target=b[0]==0xe9?a+5+*(const int32_t*)(b+1):b[0]==0xff&&b[1]==0x25?**(uintptr_t**)(b+2):0;
        lockstep::where((void*)target,where,sizeof(where));
        char line[300];snprintf(line,sizeof(line),"lockstep: %s thunk %s: %02x %02x %02x %02x %02x %02x -> %s",when,t.name,b[0],b[1],b[2],b[3],b[4],b[5],where);log_line(line);
    }
}
static void ls_experiment_tick(){
    static const char *at=getenv("DRTC_LS_EXPERIMENT");static uint64_t first;static bool done;
    if(!at||done)return;
    if(!first){first=GetTickCount64();ls_log_thunks("first tick");}
    if(GetTickCount64()-first<strtoull(at,nullptr,10))return;
    ls_log_thunks("start");
    done=true;
    const char *fixture=getenv("DRTC_LS_FIXTURE");
    for(const char *name:{"0.save","0.slot"}){
        char from[MAX_PATH],to[MAX_PATH];snprintf(from,sizeof(from),"%s\\%s",fixture?fixture:".",name);snprintf(to,sizeof(to),"%s\\%s",save_dir,name);
        if(!CopyFileA(from,to,FALSE)){char t[600];snprintf(t,sizeof(t),"lockstep: couldn't copy %s",from);log_line(t);}
    }
    ls_sync_armed=true;lockstep::init_pin=ls_init_pin;ls_bind_sync();
    log_line("lockstep: experiment: loading the run (the clock starts inside the load handler)");
    ((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)("0 saveslot! cyoa{ continue-the-saved-game-here }");
}
static void set_status(const char *s){snprintf(status_text,sizeof(status_text),"%s",s);log_line(s);}
static bool load_access(){
    char list[2048];DWORD n=GetPrivateProfileStringA("Access","AllowedSteamIDs","",list,sizeof(list),config_path);
    if(n>=sizeof(list)-1||!access.parse(list)){access_valid=false;access.count=0;set_status("Invalid allowlist. Access denied to everyone.");return false;}
    access_valid=true;return true;
}
static bool member(uint64_t id){
    if(!lobby_id||!id)return false;
    int n=p_SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(matchmaking,lobby_id);
    if(n<1||n>4)return false;
    for(int i=0;i<n;i++)if(p_SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(matchmaking,lobby_id,i)==id)return true;
    return false;
}
static bool lobby_pack_matches(){
    return !strcmp(p_SteamAPI_ISteamMatchmaking_GetLobbyData(matchmaking,lobby_id,"drtc-online-protocol"),drnet::VersionText)
        &&!strcmp(p_SteamAPI_ISteamMatchmaking_GetLobbyData(matchmaking,lobby_id,"drtc-online-pack"),dr_content_fingerprint_hex);
}
static uint64_t guests[16];
static std::vector<uint64_t> removed_guests;
static bool removed(uint64_t id){return std::find(removed_guests.begin(),removed_guests.end(),id)!=removed_guests.end();}
static bool grant(uint64_t id){for(auto &g:guests)if(g==id||!g){g=id;return true;}return false;}
static bool granted(uint64_t id){for(auto g:guests)if(g&&g==id)return true;return false;}
#include "invite_code.h" // Death Road Together: friend codes
static bool friend_and_allowed(uint64_t id){
    return p_SteamAPI_ISteamFriends_GetFriendRelationship(friends_api,id)==k_EFriendRelationshipFriend;
}
static bool allowed(uint64_t id,bool authenticated){
    return !removed(id) && access_valid && authenticated && drnet::individual_steam_id(id) && id!=self_id && member(id) && (friend_and_allowed(id)||invite_code::holds_code(id)||(!hosting&&invite_code::joining[0]&&id==approved_host))
        && (access.contains(id)||(hosting&&(open_lobby||granted(id)||invite_code::holds_code(id)||(steam_dialog_lobby&&steam_dialog_lobby==lobby_id&&friend_and_allowed(id))))||(!hosting&&id==approved_host));
}
static bool recovery_expired();
static bool recovery_lobby;
static uint64_t skipped_members[3];
static void checkpoint_notice_tick();
static uint64_t hold_since,retry_after;
static uint32_t hold_generation,remote_generation;
static unsigned waiting_seats;
static int remote_wait=120,hold_limit=120;
static bool host_missing,authority_lost,session_abandoned,skip_wait;
static unsigned present_guests;
static uint32_t run_serial,remote_run;
static bool run_announced,verify_returning_run;
static void end_hold();
static void hold_peer(int seat);
static void lose_host();
static bool recovery_record(Peer &,const drnet::Packet &);
static void recovery_tick();
static void reconnect_owner();
static int wait_option(int action);
static const char *wait_label();
static Peer *admission_slot(uint64_t id){
    if(recovery_expired()||(hold_since&&skip_wait))return nullptr;
    if(!party_active)return unused();
    for(int i=0;i<3;i++)if(!peers[i].connection&&seats[i+1].id==id)return &peers[i];
    return nullptr;
}
static void reserve_disconnect(int seat);
static bool restore_guest(Peer &peer);
static bool recovery_snapshot(Peer &);
static bool check_scene(Peer &,const drmission::Frame &,const drmission::TileRow *,const drmission::Actor *);
static bool send_wait_policy(Peer &);
static void close_connection(Peer &peer,const char *why,int reason=1001){
    auto connection=peer.connection;
    if(connection&&sockets){sockets->CloseConnection(connection,reason,why,false);connection=0;}
    if(hosting){
        int seat=int(&peer-peers)+1;
        if(party_active&&seats[seat].id&&reason!=1003&&reason!=1004&&reason!=1005){
            if(peer.session.phase==drnet::Phase::Ready)reserve_disconnect(seat);
        }else seats[seat]={};
    }
    peer=Peer{};
}
static void leave(bool explicit_leave=false){
    end_hold();host_missing=authority_lost=session_abandoned=false;present_guests=0;remote_run=0;run_announced=verify_returning_run=false;remote_wait=120;remote_generation=0;
    clear_preview();reset_run_navigation();removed_guests.clear();
    vote_reset();
    mission_reset();
    party_active=false;recovery_lobby=false;memset(skipped_members,0,sizeof(skipped_members));
    for(auto &p:peers)close_connection(p,"Session closed",explicit_leave?1004:1001);
    memset(guests,0,sizeof(guests));clear_party();owner_from_invite=0;want_open=open_lobby=invite_after_create=false;approved_host=accepted_lobby=0;
    if(listener){sockets->CloseListenSocket(listener);listener=0;}
    if(lobby_id&&matchmaking)p_SteamAPI_ISteamMatchmaking_LeaveLobby(matchmaking,lobby_id);
    lobby_id=host_id=0;hosting=false;invite_code::reset();set_status("Lobby closed.");
}
static void invite_code::leave_for_code(){leave();}
static bool connection_authorized(const SteamNetConnectionInfo_t &info){
    uint64_t id=info.m_identityRemote.GetSteamID64();
    bool authenticated=!(info.m_nFlags&(k_nSteamNetworkConnectionInfoFlags_Unauthenticated|k_nSteamNetworkConnectionInfoFlags_Unencrypted|k_nSteamNetworkConnectionInfoFlags_LoopbackBuffers));
    return allowed(id,authenticated)&&(hosting||id==host_id);
}
static bool configure_lanes(HSteamNetConnection conn){
    if(!sockets||!conn)return false;
    // Lane 0 (priority 0, highest-frequency 60 Hz packet): unreliable PlayerMotion.
    // Lane 1 (priority 1): single ordered reliable stream (preserves causal order of MissionEnd/Recovery/Scenes).
    // Optional resident terrain is served only after both gameplay lanes.
    const int priorities[3]={0,1,2};
    const uint16 weights[3]={1,1,1};
    if(sockets->ConfigureConnectionLanes(conn,3,priorities,weights)==k_EResultOK)return true;
    sockets->ConfigureConnectionLanes(conn,2,priorities,weights);
    return false;
}
static bool send_packet(Peer &peer,Type type,const void *body,size_t size){
    auto connection=peer.connection;auto &session=peer.session;
    if(!connection||session.tx==UINT32_MAX)return false;
    uint8_t data[drnet::MaxPacketBytes];size_t n=drnet::encode(data,type,session.tx+1,session.nonce,body,size);
    if(!n)return false;
    bool sent=false;
    if(netutils){
        if(auto *msg=netutils->AllocateMessage(int(n))){
            memcpy(msg->m_pData,data,n);
            msg->m_conn=connection;
            msg->m_nFlags=k_nSteamNetworkingSend_ReliableNoNagle;
            msg->m_idxLane=1;
            int64 res=0;
            sockets->SendMessages(1,&msg,&res,true);
            sent=res>0;
        }
    }else{
        sent=sockets->SendMessageToConnection(connection,data,uint32_t(n),k_nSteamNetworkingSend_ReliableNoNagle,nullptr)==k_EResultOK;
    }
    if(sent)++session.tx;
    if(sent&&session.host)peer.backlog.sent(n,mission::monotonic_us()); // Step 6 backlog age
    return sent;
}
// Protocol 27 location terrain: host to guest, reliable on lane 2 (served after both gameplay lanes), numbered on
// its own stream (session.tx2) so it never holds back the scene stream. Needs the three-lane configuration.
static bool send_terrain(Peer &peer,Type type,const void *body,size_t size){
    auto connection=peer.connection;auto &session=peer.session;
    if(!connection||!session.host||session.phase!=drnet::Phase::Ready||session.tx2==UINT32_MAX||!drnet::terrain_type(type))return false;
    uint8_t data[drnet::MaxPacketBytes];size_t n=drnet::encode(data,type,session.tx2+1,session.nonce,body,size);
    if(!n)return false;
    if(!peer.patch_lane||!netutils)return false;
    bool sent=false;
    if(auto *msg=netutils->AllocateMessage(int(n))){
        memcpy(msg->m_pData,data,n);
        msg->m_conn=connection;
        msg->m_nFlags=k_nSteamNetworkingSend_ReliableNoNagle;
        msg->m_idxLane=2;
        int64 res=0;
        sockets->SendMessages(1,&msg,&res,true);
        sent=res>0;
    }
    if(sent)++session.tx2;
    return sent;
}
template<class SocketAPI>
static drlight::LinkSample lighting_link_sample(SocketAPI *api,HSteamNetConnection connection){
    SteamNetConnectionRealTimeStatus_t status{};
    SteamNetConnectionRealTimeLaneStatus_t lanes[3]{};
    drlight::LinkSample out{};
    if(!api || !connection || api->GetConnectionRealTimeStatus(connection,&status,3,lanes)!=k_EResultOK)return out;
    out.available=true;out.ping=status.m_nPing;
    const float a=status.m_flConnectionQualityLocal,b=status.m_flConnectionQualityRemote;
    out.delivery=(a<0 || b<0)?std::max(a,b):std::min(a,b);
    for(const auto& lane:lanes){
        out.queue_us=std::max<int64_t>(out.queue_us,lane.m_usecQueueTime);
        out.pending_bytes+=int64_t(lane.m_cbPendingReliable)+lane.m_cbPendingUnreliable;
    }
    return out;
}
static void update_lighting_budget(Peer& p,uint64_t now){
    if(!p.light_governor.due(now))return;
    auto sample=lighting_link_sample(sockets,p.connection);
    const bool before=p.light_governor.rate!=0;
    p.light_governor.observe(now,sample);
    if(before!=(p.light_governor.rate!=0)){
        for(unsigned seat=0;seat<3;++seat)if(&p==&peers[seat]){
            char line[64];snprintf(line,sizeof(line),"P%u live lighting %s",seat+2,
                                  p.light_governor.rate?"resumed":"off");
            log_line(line);
        }
    }
}
// Lane 0, UnreliableNoNagle, newest-wins counter per direction (session.utx), direction-separated nonce.
// Host->guest PlayerMotion and ActorMotion, guest->host MissionInput only.
static bool send_unreliable(Peer &peer,Type type,const void *body,size_t size){
    auto connection=peer.connection;auto &session=peer.session;
    if(!connection||session.phase!=drnet::Phase::Ready||session.utx==UINT64_MAX)return false;
    if(session.host?(type!=Type::PlayerMotion&&type!=Type::ActorMotion&&type!=Type::RoomPrefetch&&type!=Type::LiveLight&&type!=Type::LiveEmitters&&type!=Type::BloodEvents):type!=Type::MissionInput)return false;
    if(type==Type::BloodEvents && !peer.patch_lane)return false; // cosmetic: only on the low-priority lane
    if(type==Type::LiveLight || type==Type::LiveEmitters){
        if(!peer.patch_lane)return false;
        const auto now=GetTickCount64();
        update_lighting_budget(peer,now);
        if(!peer.light_governor.admit(now,unsigned(drnet::UnreliableHeaderBytes+size)))return false;
    }
    uint8_t domain_nonce[16];drnet::Session::derive_unreliable_nonce(session.nonce,session.host,domain_nonce);
    uint8_t data[drnet::MaxPacketBytes];
    size_t n=drnet::encode_unreliable(data,type,session.utx+1,domain_nonce,body,size);
    if(!n)return false;
    if(!netutils)return false;
    auto *msg=netutils->AllocateMessage(int(n));
    if(!msg)return true;
    memcpy(msg->m_pData,data,n);
    msg->m_conn=connection;
    msg->m_nFlags=type==Type::RoomPrefetch?k_nSteamNetworkingSend_UnreliableNoDelay:k_nSteamNetworkingSend_UnreliableNoNagle;
    msg->m_idxLane=(type==Type::RoomPrefetch||type==Type::LiveLight||type==Type::LiveEmitters||type==Type::BloodEvents)?2:0;
    int64 res=0;
    sockets->SendMessages(1,&msg,&res,true);
    if(res>0){++session.utx;return true;}
    return res==-int64(k_EResultLimitExceeded);
}
static bool send_unreliable_motion(Peer &peer,const drmission::PlayerMotion &m){
    return send_unreliable(peer,Type::PlayerMotion,&m,sizeof(m));
}
static bool send_unreliable_input(Peer &peer,const drmission::InputState &v){
    return send_unreliable(peer,Type::MissionInput,&v,sizeof(v));
}
// Handles one decoded unreliable packet after Session::accept_unreliable (shared by the Steam and QA
// transports). Returns false for a packet that counts as malformed. Sets kick on a sustained input flood.
static bool receive_unreliable(Peer &peer,const drnet::Packet &packet,drnet::UnreliableStatus us,uint64_t now,bool &kick){
    kick=false;
    if(us==drnet::UnreliableStatus::Invalid)return false;
    if(packet.type==Type::LiveLight||packet.type==Type::LiveEmitters||packet.type==Type::BloodEvents){
        if(us==drnet::UnreliableStatus::Stale)return true;
        if(now-peer.light_window>=1000){peer.light_window=now;peer.light_packets=0;}
        return ++peer.light_packets<=4096 && mission_receive(peer,packet);
    }
    if(packet.type==Type::RoomPrefetch){
        if(us==drnet::UnreliableStatus::Stale)return true;
        if(now-peer.patch_window>=1000){peer.patch_window=now;peer.patch_records=0;}
        if(peer.patch_records>=3)return true;
        ++peer.patch_records;
        return mission_receive(peer,packet);
    }
    if(packet.type==Type::PlayerMotion){
        drmission::PlayerMotion pm{};memcpy(&pm,packet.body,sizeof(pm));
        if(!drmission::valid_motion_wire(pm))return false;
        if(packet.size>sizeof(pm)){
            // Protocol 27 door proof: the published frame and window of the recipient's new room, and the
            // prefetch ticket it matched (0: none).
            drnet::DoorProof proof{};memcpy(&proof,packet.body+sizeof(pm),sizeof(proof));
            if(!drnet::valid_door_proof(proof,pm.frame) || !(pm.own.flags&drmission::OwnPresent))return false;
        }
        if(us==drnet::UnreliableStatus::Stale)return true;
        if(now-peer.world_window>=1000){peer.world_window=now;peer.world_packets=0;}
        return ++peer.world_packets<=2048&&mission_receive(peer,packet);
    }
    if(packet.type==Type::ActorMotion){
        if(packet.size<drmission::ActorMotionHeader||packet.size>sizeof(drmission::ActorMotion))return false;
        drmission::ActorMotion am{};memcpy(&am,packet.body,packet.size);
        if(!drmission::valid_actor_motion(am,packet.size))return false;
        if(us==drnet::UnreliableStatus::Stale)return true;
        if(now-peer.world_window>=1000){peer.world_window=now;peer.world_packets=0;}
        return ++peer.world_packets<=2048&&mission_receive(peer,packet);
    }
    if(packet.type==Type::MissionInput){
        drmission::InputState in{};memcpy(&in,packet.body,sizeof(in));
        if(!drmission::valid_input_state(in))return false;
        if(us==drnet::UnreliableStatus::Stale)return true;
        const auto rr=peer.input_rate.check(now);
        if(rr==drnet::RateResult::Kick){kick=true;return true;}
        if(rr==drnet::RateResult::Drop){++peer.soft_dropped_inputs;return true;}
        return mission_receive(peer,packet);
    }
    return false;
}
static void on_connection(SteamNetConnectionStatusChangedCallback_t *event){
    if(GetCurrentThreadId()!=main_thread)return;
    auto &info=event->m_info;auto handle=event->m_hConn;uint64_t id=info.m_identityRemote.GetSteamID64();
    Peer *p=by_handle(handle);
    if(info.m_eState==k_ESteamNetworkingConnectionState_Connecting){
        if(!hosting){if(!p||id!=host_id)sockets->CloseConnection(handle,1002,"Unexpected peer",false);return;}
        if(party_active&&id&&std::find(skipped_members,skipped_members+3,id)!=skipped_members+3){
            sockets->CloseConnection(handle,1004,"Recovery wait ended",false);return;
        }
        if(authority_lost||info.m_hListenSocket!=listener||by_id(id)||!allowed(id,true)||!(p=admission_slot(id))){
            sockets->CloseConnection(handle,1002,"Peer not permitted",false);return;
        }
        p->connection=handle;p->peer_id=id;p->connected_at=GetTickCount64();
        if(sockets->AcceptConnection(handle)!=k_EResultOK)close_connection(*p,"Accept failed");
    }else if(info.m_eState==k_ESteamNetworkingConnectionState_Connected){
        if(!p||!connection_authorized(info)||p->peer_id!=id){
            if(p)close_connection(*p,"Authenticated peer not permitted");
            else sockets->CloseConnection(handle,1002,"Unexpected peer",false);
            return;
        }
        p->last_message=p->connected_at=GetTickCount64();uint8_t seed[16]={};
        if(hosting&&BCryptGenRandom(nullptr,seed,sizeof(seed),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0){close_connection(*p,"Nonce generation failed");return;}
        p->patch_lane=configure_lanes(handle);
        p->session.begin(hosting,dr_content_fingerprint,seed);
        // Input totals and baselines restart with every connection (both sides start from zero).
        p->guest_input={};p->input_counters={};p->input_rate={};p->input_sent_us=0;p->input_useq=p->applied_input=p->input_ticks=0;
        p->backlog.reset();p->hiccup.reset();p->input_age.reset();p->input_rx_ms=0;
        if(hosting&&!send_packet(*p,Type::Challenge,dr_content_fingerprint,32))close_connection(*p,"Challenge failed");
    }else if(info.m_eState==k_ESteamNetworkingConnectionState_ClosedByPeer||info.m_eState==k_ESteamNetworkingConnectionState_ProblemDetectedLocally){
        if(p){close_connection(*p,"Peer disconnected",info.m_eEndReason==1004?1004:1001);
            if(hosting){
                if(hold_since&&info.m_eEndReason==1004&&std::none_of(seats+1,seats+4,[](const drnet::Seat &s){return s.id!=0;}))
                    session_abandoned=true;
                push_roster();
            }else if(party_active&&(host_missing||info.m_eEndReason!=1002)&&info.m_eEndReason!=1003&&info.m_eEndReason!=1004&&info.m_eEndReason!=1005)lose_host();
            else if(ls_online&&lobby_id&&(info.m_eEndReason<1002||info.m_eEndReason>1005)){if(!ls_reconnect_from)ls_reconnect_from=GetTickCount64();set_status("Lost the host's connection. Reconnecting...");}
            else {leave();if(info.m_eEndReason==1003)set_status("The host removed you from the lobby.");else if(info.m_eEndReason==1005)set_status("Disconnected by host: packet rate limit exceeded.");}}
        else sockets->CloseConnection(handle,1001,"Closed",false);
    }
}
static HSteamListenSocket listen_private(){
    SteamNetworkingConfigValue_t opts[2];
    opts[0].SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,(void*)on_connection);
    opts[1].SetInt32(k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable,0); // SDR only; no direct-IP route
    return sockets->CreateListenSocketP2P(17,2,opts);
}
static void poll_lobby(){
    if(!pending_call)return;bool failed=false;
    if(!p_SteamAPI_ISteamUtils_IsAPICallCompleted(utils,pending_call,&failed))return;
    uint64_t call=pending_call;int kind=pending_kind;pending_call=0;pending_kind=0;
    if(failed){clear_preview();approved_host=accepted_lobby=0;show_invite_status("Steam lobby request failed.");return;}
    if(kind==1){
        LobbyCreated_t r{};
        if(!p_SteamAPI_ISteamUtils_GetAPICallResult(utils,call,&r,sizeof(r),LobbyCreated_t::k_iCallback,&failed)||failed||r.m_eResult!=k_EResultOK){set_status("Private lobby creation failed.");return;}
        lobby_id=r.m_ulSteamIDLobby;host_id=self_id;hosting=true;
        if(p_SteamAPI_ISteamMatchmaking_GetLobbyOwner(matchmaking,lobby_id)!=self_id||!member(self_id)){leave();set_status("Lobby ownership check failed.");return;}
        if(!p_SteamAPI_ISteamMatchmaking_SetLobbyData(matchmaking,lobby_id,"drtc-online-protocol",drnet::VersionText)||
           !p_SteamAPI_ISteamMatchmaking_SetLobbyData(matchmaking,lobby_id,"drtc-online-pack",dr_content_fingerprint_hex)){
            leave();set_status("Lobby metadata setup failed.");return;
        }
        if(game_mode&&!publish_shop()){leave();set_status("Could not publish Unlocks upgrades.");return;}
        private_lobby_created=true;seats[0].id=self_id;open_lobby=want_open;
        listener=listen_private();if(!listener){leave();set_status("Steam relay listener unavailable.");return;}
        private_listener_created=true;
        set_status(open_lobby?"Lobby open to Steam friends.":"Private lobby ready.");
        if(invite_after_create&&game_mode)open_invites();
    }else{
        LobbyEnter_t r{};
        if(!p_SteamAPI_ISteamUtils_GetAPICallResult(utils,call,&r,sizeof(r),LobbyEnter_t::k_iCallback,&failed)||failed||r.m_EChatRoomEnterResponse!=k_EChatRoomEnterResponseSuccess){clear_preview();approved_host=accepted_lobby=0;show_invite_status("Joining the private lobby failed. An invite may be required.");return;}
        if(game_mode)dismiss_local_panel();
        lobby_id=r.m_ulSteamIDLobby;hosting=false;host_id=p_SteamAPI_ISteamMatchmaking_GetLobbyOwner(matchmaking,lobby_id);
        if(game_mode&&!preview_matches(lobby_id)){leave();show_invite_status("The host upgrades changed. Join again to review them.");return;}
        if(!lobby_pack_matches()){
            leave();show_invite_status("Can't join: your game files differ from the host's.");return;
        }
        if(owner_from_invite==lobby_id&&!approved_host&&friend_and_allowed(host_id))approved_host=host_id;
        if(invite_code::joining[0]&&!approved_host)approved_host=host_id; // (joined with a friend code)
        owner_from_invite=0;
        if((approved_host&&host_id!=approved_host)||!member(self_id)||!allowed(host_id,true)){
            leave();show_invite_status("Host is not allowed.");return;
        }
        // a friend code: our secret goes into our member data first, and we connect once the host can see it
        if(invite_code::joining[0]){invite_code::announce();invite_code::connect_at=GetTickCount64()+2000;set_status("Joining with the friend code...");return;}
        reconnect_owner();
    }
}
static void reconnect_owner(){
        SteamNetworkingIdentity identity{};identity.SetSteamID64(host_id);
        SteamNetworkingConfigValue_t opts[2];opts[0].SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,(void*)on_connection);
        opts[1].SetInt32(k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable,0);
        auto &p=peers[0];p.peer_id=host_id;p.connection=sockets->ConnectP2P(identity,17,2,opts);p.connected_at=GetTickCount64();
        if(!p.connection){if(!host_missing)leave();set_status("Steam relay connection failed.");}else set_status("Connecting to the authenticated lobby owner...");
}
static void push_roster(){
    uint8_t wire[drnet::SeatBytes];
    for(auto &p:peers)if(p.connection&&p.session.phase==drnet::Phase::Ready){
        for(int i=0;i<4;i++){drnet::write_seat(wire,i,seats[i]);if(!send_packet(p,Type::SeatUpdate,wire,sizeof(wire))){close_connection(p,"Roster send failed");break;}}
    }
}
namespace lsnet{static void receive(int from,const uint8_t *b,size_t n);}
static void poll_messages(Peer &peer,uint64_t now){
    auto &connection=peer.connection;auto &peer_id=peer.peer_id;auto &session=peer.session;
    auto &connected_at=peer.connected_at;auto &last_message=peer.last_message;auto &last_ping=peer.last_ping;auto &rate=peer.rate;
    if(!connection)return;
    if(connected_at&&now>connected_at+15000&&session.phase!=drnet::Phase::Ready){close_connection(peer,"Handshake timeout");set_status("Transport handshake timed out.");return;}
    SteamNetConnectionInfo_t info{};
    if(!sockets->GetConnectionInfo(connection,&info)){if(now>std::max(last_message,connected_at)+15000)close_connection(peer,"Transport unavailable");return;}
    if(info.m_eState!=k_ESteamNetworkingConnectionState_Connected)return;
    if(!connection_authorized(info)||info.m_identityRemote.GetSteamID64()!=peer_id){close_connection(peer,"Permission revoked");set_status("Peer permission revoked.");return;}
    SteamNetworkingMessage_t *messages[96];int count=sockets->ReceiveMessagesOnConnection(connection,messages,hosting?32:96);
    for(int i=0;i<count;i++){
        auto message=messages[i];drnet::Packet packet{};
        // A rejected packet closes the peer. Release the rest of this batch without
        // letting an already-queued packet act on the cleared peer or seat.
        if(!connection){message->Release();continue;}
        if(message->m_cbSize>=3&&static_cast<const uint8_t*>(message->m_pData)[0]=='L'&&static_cast<const uint8_t*>(message->m_pData)[1]=='S'&&
           message->m_conn==connection&&message->m_identityPeer.GetSteamID64()==peer_id&&session.phase==drnet::Phase::Ready){ // lockstep (ls_net.h)
            lsnet::receive(int(&peer-peers),static_cast<const uint8_t*>(message->m_pData),size_t(message->m_cbSize));last_message=now;message->Release();continue;
        }
        const bool raw_unrel=message->m_cbSize>=6&&static_cast<const uint8_t*>(message->m_pData)[5]==1;
        if(raw_unrel){
            bool ok_unrel=false;
            if(message->m_conn==connection&&message->m_identityPeer.GetSteamID64()==peer_id&&
               drnet::decode(message->m_pData,size_t(message->m_cbSize),packet)&&packet.unreliable){
                bool kick=false;
                ok_unrel=receive_unreliable(peer,packet,session.accept_unreliable(packet),now,kick);
                if(kick){
                    message->Release();
                    close_connection(peer,"Rate limit exceeded",1005);
                    set_status("Peer disconnected: packet rate limit exceeded.");
                    continue;
                }
                if(ok_unrel)last_message=now;
            }
            message->Release();
            if(!ok_unrel&&rate.check_malformed_unreliable(now)==drnet::RateResult::Kick){
                close_connection(peer,"Rate limit exceeded",1005);
                set_status("Peer disconnected: packet rate limit exceeded.");
            }
            continue;
        }
        bool valid=message->m_conn==connection&&message->m_identityPeer.GetSteamID64()==peer_id&&
                   message->m_cbSize>=0&&drnet::decode(message->m_pData,size_t(message->m_cbSize),packet)&&session.accept(packet);
        if(valid){
            if(!hosting&&(packet.type==Type::PlayerMotion||drnet::terrain_type(packet.type)||packet.type==Type::MissionTileCol||packet.type==Type::MissionActorRemovals||(packet.type>=Type::MissionFrame&&packet.type<=Type::MissionActors)||packet.type==Type::VoteText||
                         packet.type==Type::CrewEntry||packet.type==Type::Resident||packet.type==Type::Appearance||packet.type==Type::MenuState)){
                if(now-peer.world_window>=1000){peer.world_window=now;peer.world_packets=0;}
                // 20 Hz delta scenes + 60 Hz player poses + room keyframes with room for roster updates.
                valid=++peer.world_packets<=2048;
            }else{
                // MissionInput never arrives here (unreliable only since Protocol 24), so Drop does not occur.
                const auto rr=rate.check(packet.type,now);
                if(rr==drnet::RateResult::Drop){
                    last_message=now;message->Release();continue;
                }else if(rr==drnet::RateResult::Kick){
                    message->Release();
                    close_connection(peer,"Rate limit exceeded",1005);
                    set_status("Peer disconnected: packet rate limit exceeded.");
                    continue;
                }
            }
        }
        if(valid){
            if((packet.type==Type::Ready||packet.type==Type::Hello)&&(recovery_expired()||(hold_since&&skip_wait))){
                message->Release();close_connection(peer,"Recovery wait ended",1004);continue;
            }
            last_message=now;
            if(packet.type==Type::Challenge)valid=send_packet(peer,Type::Hello,dr_content_fingerprint,32);
            else if(packet.type==Type::Hello)valid=send_packet(peer,Type::Ready,dr_content_fingerprint,32);
            else if(packet.type==Type::Ping)valid=send_packet(peer,Type::Pong,packet.body,8);
            else if(packet.type==Type::Pong){
                uint64_t stamp;memcpy(&stamp,packet.body,8);
                if(stamp<=last_ping&&stamp>peer.last_applied)peer.last_applied=stamp;
                pings_received++;
            }
            if(valid&&packet.type==Type::Hello){
                if(game_mode)valid=send_wait_policy(peer);
                if(valid){auto &seat=seats[1+(&peer-peers)];if(!party_active&&!seat.id)seat={}; // (a bot there makes room)
                    seat.id=peer_id;push_roster();}
                if(valid&&peer.connection&&party_active)valid=restore_guest(peer)&&recovery_snapshot(peer);}
            if(valid&&packet.type==Type::Ready&&game_mode&&!host_missing&&!ls_reconnect_from&&!preview_matches(lobby_id)){ // (lockstep: someone coming back already looked)
                message->Release();leave();set_status("Host upgrades changed before joining. Review them again.");continue;
            }
            if(valid&&packet.type==Type::Ready&&host_missing){
                verify_returning_run=true;end_hold();vote_reset();mission_reset();host_missing=false;
            }
            if(valid&&packet.type==Type::Ready){guest_draft=seats[0].character;memset(seats,0,sizeof(seats));if(game_mode)finish_join();set_status("Joined the party.");}
            if(packet.type==Type::Recovery){valid=recovery_record(peer,packet);}
            else if((hold_since||peer.input_barrier)&&hosting&&(packet.type==Type::MenuCommand||
                     packet.type==Type::VotePick||packet.type==Type::RoadPause||packet.type==Type::ReturnLobby)){
                // The old connection can have reliable gameplay commands in flight.
            }else if(ls_online&&!hosting&&packet.type>=Type::MissionFrame&&packet.type!=Type::LobbyRules&&
                     packet.type!=Type::ReturnLobby&&packet.type!=Type::Recovery){
                // lockstep: every PC runs the game itself, so the host's streamed run (rooms, road, votes) isn't used
            }else if(packet.type==Type::Pick){
                drnet::Character c{};memcpy(&c,packet.body,sizeof(c));
                valid=drnet::valid_character(c)&&engine_valid(c);
                if(valid&&!party_active){seats[1+(&peer-peers)].character=c;push_roster();}
            }else if(packet.type==Type::SeatUpdate){
                drnet::Seat seat{};valid=drnet::read_seat(packet.body,seat)&&engine_valid(seat.character);
                if(valid){int i=packet.body[0];valid=i==0?seat.id==host_id:(!seat.id||(drnet::individual_steam_id(seat.id)&&seat.id!=host_id));
                    if(valid){seats[i]=seat;if(i&&seat.id==self_id&&guest_draft.name[0]){
                        if(!seat.character.name[0])send_packet(peer,Type::Pick,&guest_draft,sizeof(guest_draft));
                        guest_draft={};}}}
            }else if(packet.type==Type::Collect){
                drnet::Character c{};memcpy(&c,packet.body,sizeof(c));valid=engine_valid(c)&&c.rare&&c.special&&c.name[0];
                if(valid&&party_active)valid=receive_rare(c);
            }else if(packet.type==Type::Activity){valid=receive_activity(packet.body[0]);}
            else if(packet.type==Type::RoadPause)valid=receive_road_pause(packet.body[0]);
            else if(packet.type==Type::RoadHud)valid=receive_road_hud(packet);
            else if(packet.type==Type::ReturnLobby)valid=receive_return(packet.body[0]);
            else if(packet.type==Type::Award){valid=packet.body[0]<=60&&packet.body[1]>0&&packet.body[1]<=99;
                if(valid&&party_active)received_award(packet.body[0],packet.body[1]);}
            else if(packet.type==Type::LivingSeats)valid=mission_receive(peer,packet);
            else if(packet.type==Type::StatGain)valid=shared_progress(packet);
            else if(packet.type>=Type::VoteOpen&&packet.type<=Type::VoteRoll)valid=vote_receive(peer,packet);
            else if(packet.type>=Type::MissionFrame)valid=mission_receive(peer,packet);
        }
        message->Release();
        if(!valid){close_connection(peer,"Invalid protocol message");set_status("Peer disconnected: invalid message or mismatched pack.");}
    }
    if(connection&&session.phase==drnet::Phase::Ready){
        if(now>last_message+15000){close_connection(peer,"Heartbeat timeout");set_status("Peer timed out.");return;}
        if(now-last_ping>=1000){uint8_t t[8];memcpy(t,&now,8);if(!send_packet(peer,Type::Ping,t,8))close_connection(peer,"Send failed");last_ping=now;}
    }
}
static void report(){
    // No Steam IDs (own or lobby) in the report: it sits in the save folder and gets shared with bug reports.
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\online-probe.json",save_dir);FILE *f=fopen(path,"w");if(!f)return;
    fprintf(f,"{\n \"interfaces_available\":%s,\n \"self_identity_known\":%s,\n \"auth_status\":%d,\n \"relay_status\":%d,\n \"private_lobby_created\":%s,\n \"private_listener_created\":%s,\n \"lobby_present\":%s,\n \"allowed_peers\":%u,\n \"transport_ready\":%s,\n \"pongs_received\":%u,\n \"playable_online\":false\n}\n",available?"true":"false",self_id?"true":"false",auth_status,relay_status,private_lobby_created?"true":"false",private_listener_created?"true":"false",lobby_id?"true":"false",(unsigned)access.count,(peers[0].session.phase==drnet::Phase::Ready||peers[1].session.phase==drnet::Phase::Ready||peers[2].session.phase==drnet::Phase::Ready)?"true":"false",pings_received);fclose(f);
}
static bool init_steam(){
    api=GetModuleHandleA("steam_api.dll");if(!api){set_status("Steam API is not loaded.");return false;}
#define BIND(name) p_##name=resolve<decltype(p_##name)>(api,#name);if(!p_##name){set_status("Steam API export unavailable: " #name);return false;}
    BIND(SteamAPI_ISteamFriends_GetFriendGamePlayed);BIND(SteamAPI_ISteamFriends_GetFriendCount);BIND(SteamAPI_ISteamFriends_GetFriendByIndex);BIND(SteamAPI_ISteamMatchmaking_InviteUserToLobby);
    BIND(SteamAPI_RegisterCallback);BIND(SteamAPI_ISteamFriends_GetFriendPersonaName);BIND(SteamAPI_ISteamFriends_GetPersonaName);BIND(SteamAPI_ISteamMatchmaking_SetLobbyType);BIND(SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit);
    BIND(SteamClient);BIND(SteamAPI_GetHSteamUser);BIND(SteamAPI_GetHSteamPipe);BIND(SteamAPI_RunCallbacks);
    BIND(SteamAPI_ISteamClient_GetISteamUser);BIND(SteamAPI_ISteamClient_GetISteamFriends);BIND(SteamAPI_ISteamClient_GetISteamMatchmaking);
    BIND(SteamAPI_ISteamClient_GetISteamUtils);BIND(SteamAPI_ISteamClient_GetISteamGenericInterface);
    BIND(SteamAPI_ISteamUser_BLoggedOn);BIND(SteamAPI_ISteamUser_GetSteamID);BIND(SteamAPI_ISteamUtils_GetAppID);
    BIND(SteamAPI_ISteamUtils_IsAPICallCompleted);BIND(SteamAPI_ISteamUtils_GetAPICallResult);
    BIND(SteamAPI_ISteamMatchmaking_CreateLobby);BIND(SteamAPI_ISteamMatchmaking_JoinLobby);BIND(SteamAPI_ISteamMatchmaking_LeaveLobby);
    BIND(SteamAPI_ISteamMatchmaking_GetLobbyOwner);BIND(SteamAPI_ISteamMatchmaking_GetNumLobbyMembers);BIND(SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex);
    BIND(SteamAPI_ISteamMatchmaking_RequestLobbyData);BIND(SteamAPI_ISteamMatchmaking_SetLobbyData);BIND(SteamAPI_ISteamMatchmaking_GetLobbyData);BIND(SteamAPI_ISteamMatchmaking_SetLobbyJoinable);
    BIND(SteamAPI_ISteamFriends_GetFriendRelationship);
#undef BIND
    // (optional: without them INVITE FRIENDS shows only our own list)
    p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog=resolve<decltype(p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog)>(api,"SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    p_SteamAPI_ISteamUtils_IsOverlayEnabled=resolve<decltype(p_SteamAPI_ISteamUtils_IsOverlayEnabled)>(api,"SteamAPI_ISteamUtils_IsOverlayEnabled");
    int huser=p_SteamAPI_GetHSteamUser(),pipe=p_SteamAPI_GetHSteamPipe();client=p_SteamClient();
    if(!client||!huser||!pipe){set_status("Steam is not initialized. Keep Steam running and own DR2C.");return false;}
    user=p_SteamAPI_ISteamClient_GetISteamUser(client,huser,pipe,"SteamUser019");
    friends_api=p_SteamAPI_ISteamClient_GetISteamFriends(client,huser,pipe,"SteamFriends015");
    matchmaking=p_SteamAPI_ISteamClient_GetISteamMatchmaking(client,huser,pipe,"SteamMatchMaking009");
    utils=p_SteamAPI_ISteamClient_GetISteamUtils(client,pipe,"SteamUtils008");
    if(!user||!friends_api||!matchmaking||!utils||!p_SteamAPI_ISteamUser_BLoggedOn(user)||p_SteamAPI_ISteamUtils_GetAppID(utils)!=252610){set_status("Steam account/AppID validation failed.");return false;}
    self_id=p_SteamAPI_ISteamUser_GetSteamID(user);if(!drnet::individual_steam_id(self_id)){set_status("No authenticated individual Steam identity.");return false;}
    sockets=(ISteamNetworkingSockets*)p_SteamAPI_ISteamClient_GetISteamGenericInterface(client,huser,pipe,STEAMNETWORKINGSOCKETS_INTERFACE_VERSION);
    netutils=(ISteamNetworkingUtils*)p_SteamAPI_ISteamClient_GetISteamGenericInterface(client,huser,pipe,STEAMNETWORKINGUTILS_INTERFACE_VERSION);
    if(!sockets||!netutils){set_status("Modern Steam networking interface is unavailable with this Steam integration.");return false;}
    SteamNetworkingIdentity identity{};
    if(!sockets->GetIdentity(&identity)||identity.GetSteamID64()!=self_id){set_status("Steam networking identity mismatch.");return false;}
    netutils->InitRelayNetworkAccess();sockets->InitAuthentication();
    set_status("Steam ready. Invite a friend or open the lobby.");return true;
}
static void finish_vm_binding();
// INVITE FRIENDS: Steam's own invite dialog (the overlay) over our invite screen (friend codes, our friend list:
// still there when the overlay is off)
static void open_invites(){
    if(hosting&&lobby_id&&p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog&&p_SteamAPI_ISteamUtils_IsOverlayEnabled&&p_SteamAPI_ISteamUtils_IsOverlayEnabled(utils)){
        steam_dialog_lobby=lobby_id;p_SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(friends_api,lobby_id);log_line("Steam invite dialog opened.");
    }
    if(game_mode)open_friend_picker();
}
// Tests only (two copies on one PC, tests/two_copies.ps1): DRTC_TEST_HOST creates a lobby and invites
// everyone; DRTC_TEST_EVAL="ms:script|ms:script" runs game script at those times. Off unless set.
static void bench_host(){
    static const bool on=getenv("DRTC_TEST_HOST")!=nullptr;static uint64_t at;static int stage;
    if(!on||!available||!game_mode)return;
    if(!at)at=GetTickCount64()+6000;
    if(GetTickCount64()<at)return;
    if(stage==0&&!lobby_id&&!pending_call&&!command){command=1;stage=1;log_line("test: creating a lobby");}
    else if(stage==1&&lobby_id&&hosting&&private_listener_created&&getenv("DRTC_TEST_NO_INVITE")){stage=2;log_line("test: lobby made, no invites (friend code test)");}
    else if(stage==1&&lobby_id&&hosting&&private_listener_created){
        int n=p_SteamAPI_ISteamFriends_GetFriendCount(friends_api,k_EFriendFlagImmediate);
        for(int i=0;i<n;i++){uint64_t id=p_SteamAPI_ISteamFriends_GetFriendByIndex(friends_api,i,k_EFriendFlagImmediate);
            if(id&&grant(id)&&p_SteamAPI_ISteamMatchmaking_InviteUserToLobby(matchmaking,lobby_id,id))log_line("test: invited a friend");}
        stage=2;
    }
}
// tests only: DRTC_TEST_RESIZE="ms:w,h[;ms:w,h...]" resizes this copy's window that long after its first tick (in
// lockstep too: the display lock keeps the game's window size, the real window may be any size)
static void test_resize(){
    static const char *rs=getenv("DRTC_TEST_RESIZE");if(!rs||!*rs)return;
    static uint64_t at;if(!at)at=GetTickCount64();
    int w=0,h=0;unsigned ms=0;
    if(sscanf(rs,"%u:%d,%d",&ms,&w,&h)==3&&GetTickCount64()-at>=ms){
        const char *next=strchr(rs,';');rs=next?next+1:"";
        auto win=lockstep::sdl_fn<void*(__cdecl*)()>("SDL_GL_GetCurrentWindow")();
        if(win)lockstep::sdl_fn<void(__cdecl*)(void*,int,int)>("SDL_SetWindowSize")(win,w,h);
        char t[80];snprintf(t,sizeof(t),"test: window resized to %dx%d",w,h);log_line(t);
    }
}
static void enter_run();static bool at_title();
static bool label_has(const char *l,const char *w){ // tests only: l contains w, any case
    for(;*l;l++){size_t i=0;while(w[i]&&l[i]&&tolower((unsigned char)l[i])==tolower((unsigned char)w[i]))i++;if(!w[i])return true;}return false;
}
static void bench_eval(){
    if(static const char *hs=getenv("DRTC_TEST_HOST_START");hs&&*hs&&game_mode&&hosting&&lobby_id){ // tests only: START GAME after <ms>[,ms...]
        static uint64_t at;if(!at)at=GetTickCount64();
        if(GetTickCount64()-at>=strtoull(hs,nullptr,10)&&at_title()){hs=strchr(hs,',');hs=hs?hs+1:"";log_line("test: host START GAME");enter_run();}
    }
    if(getenv("DRTC_TEST_VIEW_INFO")){ // tests only: log the game's view size when it changes
        static int lw,lh;int w=*(volatile int*)0x86c940,h=*(volatile int*)0x86c93c;
        if(w!=lw||h!=lh){lw=w;lh=h;char t[160];snprintf(t,sizeof(t),"test: view %dx%d scale %.3f/%.3f window %dx%d",w,h,*(float*)0x4d14ac,*(float*)0x4d14a8,*(int*)0x86db0c,*(int*)0x86db08);log_line(t);}
    }
    if(static const char *cs=getenv("DRTC_TEST_CLICK");cs&&*cs&&game_mode){ // tests only: "ms:LABEL|ms:LABEL" clicks the button with that label
        static uint64_t at;static int clicked;if(!at)at=GetTickCount64();
        int k=0;for(const char *p=cs;*p;k++){
            const char *bar=strchr(p,'|');size_t len=bar?size_t(bar-p):strlen(p);
            char item[128];snprintf(item,sizeof(item),"%.*s",int(len<127?len:127),p);char *colon=strchr(item,':');
            if(k==clicked&&colon&&GetTickCount64()-at>=strtoull(item,nullptr,10)){
                clicked++;bool hit=false;
                if(colon[1]=='@'){ // (@handler:n: the n-th visible button with that handler, e.g. the mode page's mode buttons)
                    unsigned want=0;int nth=0;sscanf(colon+2,"%x:%d",&want,&nth);
                    for(int i=0,seen=0;i<*(int*)0x6ca2e0&&!hit;i++){auto b=(uint8_t*)0x6ca300+0x150*i;
                        if(!b[0xbd]&&*(uint32_t*)(b+0xe4)==want&&seen++==nth){hit=true;((int(__cdecl*)(void*,int))uintptr_t(want))(b,3);}}
                }
                for(int i=0;i<*(int*)0x6ca2e0&&!hit;i++){auto b=(uint8_t*)0x6ca300+0x150*i;const char *l=*(char**)(b+0xc8);uint32_t h=*(uint32_t*)(b+0xe4);
                    if(!b[0xbd]&&l&&h&&(colon[1]=='~'?label_has(l,colon+2):!_stricmp(l,colon+1))){hit=true; /* (~text: a label containing it) */((int(__cdecl*)(void*,int))uintptr_t(h))(b,3);}}
                char t[160];snprintf(t,sizeof(t),"test: click %s: %s",colon+1,hit?"done":"no such button");log_line(t);
                if(!hit)for(int i=0;i<*(int*)0x6ca2e0;i++){auto b=(uint8_t*)0x6ca300+0x150*i;const char *l=*(char**)(b+0xc8);if(!b[0xbd]&&l&&*l){char u[120];snprintf(u,sizeof(u),"test:   button %d '%.60s' handler %x",i,l,*(uint32_t*)(b+0xe4));log_line(u);}}break;}
            p=bar?bar+1:p+len;
        }
    }
    static const char *spec=getenv("DRTC_TEST_EVAL");static uint64_t start;static int done;
    if(!spec||!game_mode)return;
    if(!start)start=GetTickCount64();
    int i=0;
    for(const char *p=spec;*p;i++){
        const char *bar=strchr(p,'|');size_t len=bar?size_t(bar-p):strlen(p);
        char item[512];snprintf(item,sizeof(item),"%.*s",int(len<511?len:511),p);
        char *colon=strchr(item,':');
        if(colon&&i>=done&&GetTickCount64()-start>=strtoull(item,nullptr,10)){
            done=i+1;log_line("test: eval");((void (__cdecl *)(const char*))(uintptr_t)0x48fb60)(colon+1);return;}
        if(i>=done)return;
        p=bar?bar+1:p+len;
    }
}
static void enforce_console_preference();
static void enforce_console_preference();
static void enforce_console_preference();
#include "dmath.h" // the same trig on every CPU (lockstep)
#include "ls_input.h" // lockstep: the same controls table on every copy, each player's own bindings into their pad
#include "ls_net.h"
extern "C" __declspec(dllexport) void __cdecl dr_online_tick(){
    if(!started||GetCurrentThreadId()!=main_thread)return;
    finish_vm_binding();
    if(game_mode)ls_experiment_tick();
    if(game_mode)ls_net_tick();
    test_resize();
    if(lsnet::active&&lockstep::clock_state.active){if(available)lsnet::pump();return;} // lockstep: the network only
    if(lockstep::clock_state.active&&getenv("DRTC_LS_BARE"))return; // TEST ONLY: no main-mod work while lockstep runs
    enforce_console_preference();
    uint64_t now=GetTickCount64();
    if(available){
        p_SteamAPI_RunCallbacks();sockets->RunCallbacks();poll_lobby();bench_host();bench_eval();
        if(game_mode){pump_invite();preview_tick();}
        SteamNetAuthenticationStatus_t auth{};SteamRelayNetworkStatus_t relay{};
        auth_status=sockets->GetAuthenticationStatus(&auth);relay_status=netutils->GetRelayNetworkStatus(&relay);
        if(lobby_id&&now-last_poll>1000){
            load_access();last_poll=now;
            if(game_mode&&hosting&&!party_active)publish_shop();
            if(!p_SteamAPI_ISteamUser_BLoggedOn(user)||p_SteamAPI_ISteamMatchmaking_GetLobbyOwner(matchmaking,lobby_id)!=host_id||!member(self_id)){
                if(party_active&&!hosting){if(peers[0].connection)close_connection(peers[0],"Host unavailable");lose_host();}
                else if(party_active&&hosting){
                    authority_lost=true;
                    for(int i=0;i<3;i++)if(seats[i+1].id){
                        if(peers[i].connection)close_connection(peers[i],"Host transport interrupted");
                        hold_peer(i+1);
                    }
                }
                else {leave();set_status("Steam connection or lobby ownership changed.");}
            }
            else if(!lobby_pack_matches()){leave();set_status("Different online version or installed mod pack. Lobby closed.");}
            else if(authority_lost&&hosting){
                authority_lost=false;
                if(p_SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(matchmaking,lobby_id)==1){
                    session_abandoned=true;skip_wait=true;
                }
            }
        }
        for(auto &p:peers){bool had=p.connection;poll_messages(p,now);if(had&&!p.connection){if(hosting)push_roster();else if(party_active)lose_host();else if(ls_online&&lobby_id){if(!ls_reconnect_from)ls_reconnect_from=now;}else leave();}}
        if(invite_code::connect_at&&GetTickCount64()>=invite_code::connect_at){invite_code::connect_at=0;if(lobby_id&&!hosting&&!peers[0].connection)reconnect_owner();}
        if(command){int action=command;command=0;
            if((action==1||action==3||action==6)&&!lobby_id&&!pending_call){
                if(!load_access())return;
                if(auth_status!=k_ESteamNetworkingAvailability_Current||relay_status!=k_ESteamNetworkingAvailability_Current){set_status("Steam authentication/relay is still unavailable. Refresh and retry.");return;}
                want_open=action==6;invite_after_create=action==3;pending_kind=1;
                pending_call=p_SteamAPI_ISteamMatchmaking_CreateLobby(matchmaking,want_open?k_ELobbyTypeFriendsOnly:k_ELobbyTypePrivate,4);set_status("Creating the four-player lobby...");
            }else if(action==2&&!lobby_id&&!pending_call){
                if(!load_access())return;char text[32];GetPrivateProfileStringA("Access","JoinLobby","",text,sizeof(text),config_path);
                bool from_accepted_invite=accepted_lobby!=0;
                char *end=nullptr;uint64_t id=strtoull(text,&end,10);if(accepted_lobby){id=accepted_lobby;end=text+strlen(text);accepted_lobby=0;}
                CSteamID steam_lobby(id);
                if(!id||!end||*end||!steam_lobby.IsValid()||!steam_lobby.IsLobby()){set_status("Set a valid JoinLobby ID in Online Mod/config/access.ini first.");return;}
                if(game_mode){if(!from_accepted_invite||owner_from_invite!=id)owner_from_invite=0;preview_join(id);}
                else {pending_kind=2;pending_call=p_SteamAPI_ISteamMatchmaking_JoinLobby(matchmaking,id);}
            }else if(action==6&&hosting&&!party_active){
                if(p_SteamAPI_ISteamMatchmaking_SetLobbyType(matchmaking,lobby_id,open_lobby?k_ELobbyTypePrivate:k_ELobbyTypeFriendsOnly)){
                    if(open_lobby){for(auto &p:peers)if(p.connection&&p.session.phase==drnet::Phase::Ready)grant(p.peer_id);}
                    invite_after_create=false;open_lobby=!open_lobby;set_status(open_lobby?"Lobby open to Steam friends.":"Lobby is invite only.");
                }
            }else if(action==3&&lobby_id&&hosting&&!party_active){open_invites();}
            else if(action==4&&!pending_call)leave(true);
            else if(action==5)load_access();
        }
    }else command=0;
    if(game_mode&&available){checkpoint_notice_tick();recovery_tick();}
    if(game_mode&&hold_since)return;
    if(game_mode){update_online_ui();seat_tick();progression_tick();vote_tick();mission_tick();update_tick();party_frame();text_size::menu_button_gaps();}
    if(available&&sockets){for(auto &p:peers)if(p.connection)sockets->FlushMessagesOnConnection(p.connection);}
    static uint64_t last_report;if(now-last_report>1000){report();last_report=now;}
}
// Values 1..5 are local UI actions. The network parser never evaluates strings
// or forwards packet data into the Forth interpreter.
#define FN(a,ret,...) ((ret (__cdecl *)(__VA_ARGS__))(uintptr_t)(a))
static drlocal::ConsoleGate local_console;
static drlocal::CheatSession local_cheats;
static void submit_console_line(const char*);
static bool refresh_cheat_menu=false;
static char presentation_path[MAX_PATH];
static bool ping_enabled=true;
static bool ping_option(int arg){
    if(arg==1 && *presentation_path && WritePrivateProfileStringA("Presentation","PingIndicator",ping_enabled?"0":"1",presentation_path))
        ping_enabled=!ping_enabled;
    return ping_enabled;
}
static bool console_ready=false;
static void enter_private_console(){
    // Start the interactive buffer afresh. Retail startup text includes platform diagnostics.
    FN(0x42f2b0,void,void)();
    FN(0x430950,void,void)();
    *(int*)0x720630=0;
    FN(0x42f4b0,void,void)();
}
static void render_private_console(){
    // The supported console has 1000 fixed rows of 513 bytes. Suppress private diagnostics
    // arriving during an open console before the native renderer submits any of those rows.
    auto rows=reinterpret_cast<char (*)[513]>(0x720660);
    for(int i=0;i<1000;++i)if(rows[i][0] && drlocal::filtered_console_line(rows[i],513)){
        memset(rows[i],0,sizeof(rows[i]));
        memcpy(rows[i],"[private output hidden]",sizeof("[private output hidden]"));
    }
    FN(0x42e980,void,void)();
}
static bool install_console_view(){
    auto table=reinterpret_cast<uintptr_t*>(0x4d12d0);
    if(table[0]!=0x42f4b0 || table[2]!=0x42e980)return false;
    DWORD previous;
    if(!VirtualProtect(table,3*sizeof(*table),PAGE_READWRITE,&previous))return false;
    table[0]=uintptr_t(enter_private_console);table[2]=uintptr_t(render_private_console);
    DWORD ignored;VirtualProtect(table,3*sizeof(*table),previous,&ignored);
    return true;
}
static bool console_captures(){
    return game_mode && (FN(0x4069e0,int,void)()==0x4d12d0 || *(int*)0x86c858==1);
}
static void close_local_console(){
    if(!game_mode)return;
    local_console.release=true;
    if(FN(0x4069e0,int,void)()==0x4d12d0)FN(0x475130,void,void)();
    else if(*(int*)0x86c858==1)*(int*)0x86c858=0;
}
static void enforce_console_preference(){
    if(game_mode && (!console_ready || !local_console.enabled) && console_captures())close_local_console();
}
static void sync_cheat_effects(bool reload_season){
    const bool allowed=local_cheats.effective(lobby_id && !hosting);
    FN(0x48fb60,void,const char*)(allowed?"0 dr-recruit-starting!":"dr-stop-cheat-effects");
    if(FN(0x4252c0,void*,void*,const char*)((void*)0xa3fb20,"dr-start-season")){
        if(!allowed)FN(0x48fb60,void,const char*)("0 to dr-start-season");
        else if(reload_season)FN(0x48fb60,void,const char*)("\"dr-start-season.save\" filesave{ $load-savefile }");
    }
}
static void submit_console_line(const char *line){
    const auto command=drlocal::cheat_command(line);
    if(command==drlocal::CheatCommand::Other){
        FN(0x48f9c0,void,const char*)(line);
        return;
    }
    const bool guest=lobby_id && !hosting;
    const bool available_console=console_ready && local_console.enabled && console_captures();
    bool installed=false;
    if(!guest && available_console){
        FN(0x48fb60,void,const char*)("dr-cheat-feature-installed?");
        installed=FN(0x425560,int,void*)((void*)0xa3fb20)!=0;
    }
    const bool previous=local_cheats.unlocked;
    const bool accepted=local_cheats.change(command,available_console,guest,installed);
    if(accepted && previous!=local_cheats.unlocked){sync_cheat_effects(true);refresh_cheat_menu=true;}
    FN(0x4300f0,void,const char*)(drlocal::cheat_feedback(accepted,guest,local_cheats.unlocked));
}
static bool console_option(int arg){
    if(!console_ready)return false;
    if(arg==1 && *presentation_path){
        const bool next=!local_console.enabled;
        if(WritePrivateProfileStringA("Presentation","Console",next?"1":"0",presentation_path)){
            local_console.enabled=next;
            if(!next){
                if(local_cheats.unlocked){
                    local_cheats.unlocked=false;
                    refresh_cheat_menu=true;
                    sync_cheat_effects(false);
                }
                *(int*)0xa11008=0;close_local_console();
            }
        }
    }
    return local_console.enabled;
}
static void ui_command(void *vm){int n=FN(0x425560,int,void*)(vm);
    if(n>=1&&n<=6 && drlocal::guest_console_allows(0,lobby_id&&!hosting,console_captures()))command=n;
}
static void ui_status(void *vm){FN(0x424b80,void,void*,const char*)(vm,console_captures()?"Local console":status_text);}
static void ui_lobby(void *vm){FN(0x424b80,void,void*,const char*)(vm,lobby_id?"Lobby connected":"Outside lobby");}
static void ui_pack(void *vm){char text[96];snprintf(text,sizeof(text),"Mod pack ID: %s",dr_content_fingerprint_hex[0]?dr_content_fingerprint_hex:"UNVERIFIED");FN(0x424b80,void,void*,const char*)(vm,text);}
extern "C" {
int dr_install_mouse(const char*,const char*);
void dr_mouse_lockstep(void);
int dr_mouse_enabled();
int dr_mouse_settings();
void dr_mouse_event(const uint8_t*,int,int);
int dr_wheel_available();
int dr_take_weapon_steps();
void dr_migrate_weapon_bindings();
void dr_poll_weapon_keys();
int dr_local_mouse_raid();
void dr_clear_mouse_buttons();
int dr_replica_mouse_buttons();
int dr_pointer(float*,float*);
float dr_mouse_edge(float,float);
}
static void eval_local(const char *word);
#include "update.h" // Death Road Together: in-game updates from GitHub releases
static void update_tick(){update::tick();}
#include "filecheck.h" // CHECK GAME FILES
#include "party_game.h"
#include "ls_rooms.h" // lockstep: anyone goes into any room
#include "mission_game.h"
#include "vote_game.h"
#include "ls_vote.h" // lockstep votes and dice
#include "ls_menu.h" // lockstep: the private pause menu
#include "ls_sync.h" // lockstep: split checks and reports
#include "ls_safe.h" // lockstep: exits are safe zones

#include "progression.h"
#include "mission_panel.h"
static void reserve_disconnect(int seat){
    hold_peer(seat);
    mission::panel::view.opened&=~(1u<<seat);
    mission::panel::sent[seat]={};
    mission::panel::view.notice[seat]=0;
    if(open_lobby&&!recovery_lobby&&!p_SteamAPI_ISteamMatchmaking_SetLobbyType(matchmaking,lobby_id,k_ELobbyTypePrivate))return;
    recovery_lobby=true;
    auto id=seats[seat].id;
    if(p_SteamAPI_ISteamMatchmaking_InviteUserToLobby&&access_valid&&!removed(id)&&
       (access.contains(id)||granted(id)||open_lobby)&&friend_and_allowed(id)&&joinable(true))
        p_SteamAPI_ISteamMatchmaking_InviteUserToLobby(matchmaking,lobby_id,id);
}
static bool restore_guest(Peer &peer){
    bool missing=false;
    for(int seat=1;seat<4;seat++)
        if(seats[seat].id&&peers[seat-1].session.phase!=drnet::Phase::Ready)missing=true;
    if(!missing)joinable(false);
    uint8_t activity=town_session?1:2;
    if(!send_packet(peer,Type::Activity,&activity,1))return false;
    if(run_ending){uint8_t ending=uint8_t(run_ending);return send_packet(peer,Type::Activity,&ending,1);}
    if(!send_packet(peer,Type::RoadPause,&road_state,1))return false;
    // Rebuild visual records from current engine objects on the next snapshot.
    memset(mission::appearance,0,sizeof(mission::appearance));
    memset(mission::residents,0,sizeof(mission::residents));
    mission::invalidate_char_cache();
    using namespace eventvote;
    if(ballot.id){
        auto current=host_prompt;current.members=members()&living_seats();
        if(current.mode==drvote::Timed){
            auto now=hold_since?hold_since:GetTickCount64();
            current.seconds=uint8_t(ballot.deadline>now?(ballot.deadline-now+999)/1000:1);
        }
        if(!send_packet(peer,Type::VoteOpen,&current,sizeof(current)))return false;
        for(int i=0;i<current.lines+current.count;i++)
            if(!send_packet(peer,Type::VoteText,&host_parts[i],sizeof(Text)))return false;
        if(marks.id==ballot.id&&!send_packet(peer,Type::VoteMarks,&marks,sizeof(marks)))return false;
        if(dice::roll.id==ballot.id){
            auto current_roll=dice::roll;current_roll.elapsed_ms=dice::elapsed();
            if(!send_packet(peer,Type::VoteRoll,&current_roll,sizeof(current_roll)))return false;
        }
    }
    return true;
}
#include "run_ui.h"
// Death Road Together: a seat's vote tag on its lobby card, halfway between the middle and the right edge, the same shape every time.
static void lobby_tag(uint8_t *card,int seat){
    if(seat<0||seat>3)return;
    eventvote::load_paint();if(!eventvote::particles)return;
    float x=*(float*)(card+0x10),y=*(float*)(card+0x14),w=*(float*)(card+0x20),h=*(float*)(card+0x24);
    float pixel=std::max(1.f,std::floor(h/26.f));
    uint8_t keep[96];memcpy(keep,(void*)0x4d10c0,sizeof(keep));
    eventvote::paint::tag(eventvote::particles+63,seat,x+w*.25f,y-2*pixel,pixel,uint64_t(seat+1)*1000003u+4242u); // centred on the card's 3/4 line
    memcpy((void*)0x4d10c0,keep,sizeof(keep));
}
// Death Road Together: a player's lobby card framed in their spray colour (drawn over the card's own grey frame)
static void lobby_border(uint8_t *card,int seat){
    if(seat<0||seat>3)return;
    eventvote::load_paint();if(!eventvote::particles)return;
    eventvote::dice::solid=eventvote::particles+63;
    const float x=*(float*)(card+0x10),y=*(float*)(card+0x14),w=*(float*)(card+0x20),h=*(float*)(card+0x24);
    const float t=std::max(1.f,std::floor(h/26.f))*2.f,l=std::round(x-w*.5f),top=std::round(y-h*.5f),r=std::round(x+w*.5f),b=std::round(y+h*.5f);
    const float *c=eventvote::paint::inks[seat];
    uint8_t keep[96];memcpy(keep,(void*)0x4d10c0,sizeof(keep));
    eventvote::dice::rect(l,top,r-l,t,c[0],c[1],c[2],1);eventvote::dice::rect(l,b-t,r-l,t,c[0],c[1],c[2],1);
    eventvote::dice::rect(l,top,t,b-top,c[0],c[1],c[2],1);eventvote::dice::rect(r-t,top,t,b-top,c[0],c[1],c[2],1);
    memcpy((void*)0x4d10c0,keep,sizeof(keep));FN(0x47c7d0,void,void)();
}
// Death Road Together: the mod's version and protocol, tiny in the title screen's top-left corner ("v2.0.0  p27"),
// so everyone can see they're on the same build (the version is the installed package's, overlay-manifest.json).
// Drawn from the first lobby card's draw: the title paints over anything drawn earlier.
// A guest's waiting screen while the host sets up the run: drawn over the title, under the lobby cards.
static void setup_waiting_label(){
    const float native=*(float*)0x4d14ac,w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)();
    uint8_t keep[96];memcpy(keep,(void*)0x4d10c0,sizeof(keep));
    const float pulse=.75f+.25f*std::cos(float(GetTickCount64()%1600)*.003927f);
    mission::set_position(w*.5f,h*.55f,native*1.5f);
    FN(0x409d20,void,float,float,float,float)(1.f,.85f*pulse+.15f,.3f,1.f);
    FN(0x474b80,void,const char*,int)("HOST IS SETTING UP THE RUN",1);
    mission::set_position(w*.5f,h*.55f+16.f*native,native);
    FN(0x409d20,void,float,float,float,float)(.85f,.85f,.85f,1.f);
    FN(0x474b80,void,const char*,int)("Click your card to pick your character",1);
    memcpy((void*)0x4d10c0,keep,sizeof(keep));
}
static void version_label(){
    char text[64];snprintf(text,sizeof(text),"v%s  p%s",update::installed[0]?update::installed:"?",drnet::VersionText);
    const float native=*(float*)0x4d14ac,scale=native*.6f;
    uint8_t keep[96];memcpy(keep,(void*)0x4d10c0,sizeof(keep));
    mission::set_position(0,0,scale);
    float width=FN(0x4039f0,float,void*,const char*)((void*)0xa3fb04,text); // (drawn centred; this is its width)
    mission::set_position(width*.5f+3.f*native,5.f*native,scale);
    FN(0x409d20,void,float,float,float,float)(.8f,.8f,.8f,.7f);
    FN(0x474b80,void,const char*,int)(text,0);
    memcpy((void*)0x4d10c0,keep,sizeof(keep));
}
// A failed join (invite or friend code) stays on the title for 10 s, in big letters, with what to do about it:
// a short message at the top of the screen was easy to miss ("nothing happens when I join").
static char join_notice[160];static uint64_t join_notice_until;
static void set_join_notice(const char *message){
    snprintf(join_notice,sizeof(join_notice),"%s",message);join_notice_until=GetTickCount64()+10000;
    if(strstr(message,"game files")){filecheck::again();join_notice_until+=20000;} // (time to read what the check finds)
}
static void join_notice_label(){
    if(!join_notice[0]||GetTickCount64()>=join_notice_until)return;
    const float native=*(float*)0x4d14ac,w=FN(0x404e00,float,void)(),h=FN(0x404e20,float,void)();
    uint8_t keep[96];memcpy(keep,(void*)0x4d10c0,sizeof(keep));
    mission::set_position(w*.5f,h*.345f,native*1.3f);
    FN(0x409d20,void,float,float,float,float)(1.f,.35f,.25f,1.f);
    FN(0x474b80,void,const char*,int)(join_notice,1);
    const char *hint=strstr(join_notice,"game files")?"Fix: both of you, Steam > Verify integrity of game files, then run the installer again.":
                     strstr(join_notice,"version")?"Fix: both of you, update to the newest Death Road Together (NEW UPDATE button).":nullptr;
    if(hint){mission::set_position(w*.5f,h*.345f+16.f*native,native);FN(0x409d20,void,float,float,float,float)(.9f,.9f,.9f,1.f);FN(0x474b80,void,const char*,int)(hint,1);}
    if(strstr(join_notice,"game files")){ // what CHECK GAME FILES finds on this PC
        auto line=[&](int k,const char *t,float r,float g,float b){mission::set_position(w*.5f,h*.345f+(30.f+11.f*k)*native,native);FN(0x409d20,void,float,float,float,float)(r,g,b,1.f);FN(0x474b80,void,const char*,int)(t,1);};
        if(!filecheck::done())line(0,"Checking your game files...",.7f,.7f,.7f);
        else if(filecheck::findings.empty())line(0,filecheck::verified?"Your game files are correct: the host's need fixing.":filecheck::summary,.55f,.9f,1.f);
        else{
            size_t n=filecheck::findings.size();
            for(size_t k=0;k<n&&k<3;k++)line(int(k),filecheck::findings[k].c_str(),1.f,.85f,.3f);
            char more[96];snprintf(more,sizeof(more),n>3?"...and %u more. Full list: game-files-check.txt in the Online Mod folder.":"Full list: game-files-check.txt in the Online Mod folder.",unsigned(n-3));
            line(int(n<3?n:3),more,.7f,.7f,.7f);
        }
    }
    memcpy((void*)0x4d10c0,keep,sizeof(keep));
}
#include "recovery.h"
// Boot reloads Online before the main addon registers its native words. Seal
// once its extension callback returns control to us, or on the next game tick.
static bool online_marker_pending;
static void finish_vm_binding(){
    if(!online_marker_pending)return;
    online_marker_pending=false;
    eval_local("dr-mark-online-vm");
    sync_cheat_effects(false);
}
static void bind_online_vm(){
    void *vm=(void*)0xa3fb20;
    bind_party();
    // Modular title menus from newer feature packs defer these routes.
    if(FN(0x4252c0,void*,void*,const char*)(vm,"dr-title-extra"))eval_local("' dr-extra to dr-title-extra");
    if(FN(0x4252c0,void*,void*,const char*)(vm,"dr-title-mods"))eval_local("' dr-extra to dr-title-mods");
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-online-command-native",(void*)ui_command,0);
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-online-status-native",(void*)ui_status,0);
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-online-lobby-native",(void*)ui_lobby,0);
    FN(0x4242a0,void*,void*,const char*,void*,int)(vm,"dr-online-pack-native",(void*)ui_pack,0);
    FN(0x48fb60,void,const char*)("' dr-online-command-native to dr-online-command ' dr-online-status-native to dr-online-status ' dr-online-lobby-native to dr-online-lobby ' dr-online-pack-native to dr-online-pack");
    online_marker_pending=FN(0x4252c0,void*,void*,const char*)(vm,"dr-mark-online-vm")!=nullptr;
    ls_bind_sync();
    // a lockstep lobby's host on the mode screen: its Start rebuilds the VM before the new session, so the wrapper
    // that turns that Start into "mode chosen" goes in again here (ls_net.h)
    if(ls_online&&lobby_id&&hosting&&lsnet::host_choosing&&!lsnet::active&&!lsnet::loading)lsnet::ensure_lobby_wrap();
}
static int __cdecl load_online_boot(const char *path){
    int result=FN(0x48fc20,int,const char*)(path);
    // Starting a run rebuilds the VM before posting its first game event.
    if(FN(0x4252c0,void*,void*,const char*)((void*)0xa3fb20,"dr-party-action"))
        bind_online_vm();
    return result;
}
static bool install_online_boot_hook(){
    constexpr uintptr_t boot_call=0x4901a1;
    auto *site=reinterpret_cast<uint8_t*>(boot_call);
    const uint8_t stock_call[]={0xe8,0x7a,0xfa,0xff,0xff};
    if(memcmp(site,stock_call,sizeof(stock_call)))return false;
    DWORD protection;
    if(!VirtualProtect(site,sizeof(stock_call),PAGE_EXECUTE_READWRITE,&protection))return false;
    uint32_t relative=uint32_t(reinterpret_cast<uintptr_t>(load_online_boot)-boot_call-sizeof(stock_call));
    memcpy(site+1,&relative,sizeof(relative));
    FlushInstructionCache(GetCurrentProcess(),site,sizeof(stock_call));
    DWORD previous;
    VirtualProtect(site,sizeof(stock_call),protection,&previous);
    return true;
}
extern "C" __declspec(dllexport) int __cdecl dr_online_key(uint8_t *event);
extern "C" __declspec(dllexport) int __cdecl dr_online_start(const char *game,const char *save,int register_vm){
    if(register_vm)dr_install_mouse(game,getenv("APPDATA"));
    if(started){
        if(register_vm&&!FN(0x4252c0,void*,void*,const char*)((void*)0xa3fb20,"dr-online-status-native")){
            bind_online_vm();
        }
        if(register_vm)finish_vm_binding();
        return available;
    }
    main_thread=GetCurrentThreadId();
    snprintf(game_dir,sizeof(game_dir),"%s",game);snprintf(save_dir,sizeof(save_dir),"%s",save);
    const char *installed=getenv("DRTC_ONLINE_CONFIG");
    if(installed&&*installed)snprintf(config_dir,sizeof(config_dir),"%s",installed);
    else snprintf(config_dir,sizeof(config_dir),"%s\\..\\config",game_dir);
    if(register_vm && snprintf(presentation_path,sizeof(presentation_path),"%s\\online-presentation.ini",save_dir)<int(sizeof(presentation_path))){
        ping_enabled=GetPrivateProfileIntA("Presentation","PingIndicator",1,presentation_path)!=0;
        local_console.enabled=GetPrivateProfileIntA("Presentation","Console",0,presentation_path)==1;
    }else presentation_path[0]=0;
    snprintf(config_path,sizeof(config_path),"%s\\access.ini",config_dir);
    mission::prediction_enabled=GetPrivateProfileIntA("Presentation","PredictGuestWalking",1,config_path)!=0;
    mission::remote_interp_enabled=GetPrivateProfileIntA("Presentation","InterpolateRemote",1,config_path)!=0;
    mission::movement_hz=unsigned(std::clamp<int>(GetPrivateProfileIntA("Presentation","MovementHz",60,config_path),20,60));
    mission::scene_hz=unsigned(std::clamp<int>(GetPrivateProfileIntA("Presentation","SceneHz",20,config_path),10,20));
    started=true;game_mode=register_vm!=0;load_access();
    if(load_fingerprint()&&load_content_catalog(game_dir)){
        available=init_steam();
    }
    else set_status("Launch from the Online Mod folder to verify the installed mod pack and cosmetics.");
    clear_party();if(available&&game_mode)register_invites();
    if(game_mode)update::begin();
    if(game_mode)log_line(lockstep::install_clock()?"lockstep: clock hooks in":"lockstep: clock hooks FAILED");
    if(game_mode)lsinput::install();
    if(game_mode)lsnet::install();
    if(game_mode)log_line(dmath::install()?"lockstep: deterministic maths in (sin, sinf, atan2, pow)":"lockstep: deterministic maths FAILED");
    if(game_mode){lockstep::ui_key=[](uint8_t *e){return dr_online_key(e);};log_line(lockstep::install_pads()?"lockstep: controller hooks in":"lockstep: controller hooks FAILED");}
    if(game_mode)ls_log_thunks("dr_online_start");
    if(game_mode){
        console_ready=install_console_view();
        if(!mission_install())log_line("Mission adapter unavailable for this executable.");
        if(!install_online_boot_hook())log_line("Online VM startup hook unavailable.");
        bind_online_vm();
        finish_vm_binding();
    }
    report();
    return available;
}
extern "C" __declspec(dllexport) int __cdecl dr_online_key(uint8_t *event){
    uint32_t type,scan;
    memcpy(&type,event,4);memcpy(&scan,event+16,4);
    // Tests only: two windows on one PC trade focus; the game pauses the road on focus loss. Hide that.
    if(static const bool bench=getenv("DRTC_TEST_HOST")||getenv("DRTC_TEST_GUEST_WALK")||getenv("DRTC_QA_ROAD_AUTOPICK");bench&&type==0x200&&(event[12]==13||event[12]==11)){
        static int n;if(n++<3)log_line("bench: hid a focus-lost window event");return 1;}
    if(type==0x300&&!event[13]&&scan==66){net_debug_overlay=!net_debug_overlay;return 1;}
    if(ls_net_mode&&lockstep::clock_state.active)return 0; // lockstep: our keys are the pad (Esc: the private menu, ls_menu.h)
    if(console_ready && local_console.toggle_key(type,scan,event[13]!=0)){
        if(console_captures())close_local_console();
        else if(!hold_since){local_console.release=true;dr_clear_mouse_buttons();FN(0x475120,void,void)();}
        return 1;
    }
    if(console_captures())return 0; // The native console owns text, editing and escape.
    if(hold_since){
        if(type==0x300&&!event[13]&&scan==41)skip_wait=true;
        if(type>=0x300&&type<=0x6ff)return 1;
    }
    if(type>=0x200&&type<=0x403)
        dr_mouse_event(event,mission::replica_control(),mission::local_weapon_control());
    if(type==0x400||type==0x401||type==0x402){
        memcpy(&lobby_mouse_x,event+20,4);memcpy(&lobby_mouse_y,event+24,4);
    }
    if(((type==0x300&&!event[13]&&(scan==41||scan==44))||(type==0x651&&event[12]==6))&&road_pause_key())return 1;
    if(type==0x651&&event[12]==6&&mission::panel::key(41))return 1;
    if(type!=0x300||event[13])return 0;
    if(mission::panel::key(scan))return 1;
    if(scan==43&&mission_cycle_key())return 1;
    if(scan!=41)return 0;
    int current=state();
    if(current==0x4d1364||current==0x4d1374||current==0x4d1400){
        FN(0x48ae20,void,int)(current==0x4d1400?0x4b4640:0x4b4420);return 1;
    }
    if(current==0x4d14ec){
        int popup=*(int*)0x87b164;
        if(popup==0x4b4420||popup==0x4b4640||popup==0x4b4530){
            FN(0x4749f0,void,void)();return 1;
        }
    }
    return 0;
}
extern "C" __declspec(dllexport) void __cdecl dr_online_stop(){
    if(!started||GetCurrentThreadId()!=main_thread)return;
    started=false;
    // The game bridge registers this callback with atexit. UVULA has already
    // destroyed its Forth dictionary and may have shut down Steam. In-game
    // leave() restores native menus, so it is only valid during play.
    if(!game_mode&&available)leave();
    report();
}
#ifdef DRTC_PROBE
// Exercise Steam's real transport while compiling test instrumentation only in the dedicated QA probe.
#ifdef DRTC_STEAM_TRANSPORT_QA
#define DRTC_MISSION_QA 1
#endif
#include "../../tests/steam_lobby_loopback.h"
#ifdef DRTC_STEAM_TRANSPORT_QA
#include "../../tests/light_queue_qa.h"
#undef DRTC_MISSION_QA
#endif
#include "cloud_storage.h"
int main(int argc,char **argv){
    char game[MAX_PATH];GetCurrentDirectoryA(sizeof(game),game);
    char save[MAX_PATH];const char *config=getenv("DRTC_ONLINE_CONFIG");
    if(config)snprintf(save,sizeof(save),"%s\\..\\reports",config);
    else snprintf(save,sizeof(save),"%s\\..\\reports",game);
#ifdef DRTC_STEAM_TRANSPORT_QA
    if(argc==2&&!strcmp(argv[1],"--light-queue"))snprintf(save,sizeof(save),"%s",game);
#endif
    api=LoadLibraryA("steam_api.dll");
    if(!api){fprintf(stderr,"Steam API DLL unavailable\n");return 2;}
    auto init=resolve<bool(__cdecl*)()>(api,"SteamAPI_Init");
    auto shutdown=resolve<void(__cdecl*)()>(api,"SteamAPI_Shutdown");
    if(!init||!init()){snprintf(save_dir,sizeof(save_dir),"%s",save);set_status("SteamAPI_Init failed in the standalone probe.");report();return 3;}
    if(argc>=2&&!strncmp(argv[1],"--cloud-",8)){
        int result=cloud_storage(argc,argv);if(shutdown)shutdown();return result;
    }
    int ok=dr_online_start(game,save,false);
#ifdef DRTC_STEAM_TRANSPORT_QA
    if(argc==2&&!strcmp(argv[1],"--light-queue")){
        bool passed=ok&&light_queue_probe();
        dr_online_stop();if(shutdown)shutdown();return passed?0:5;
    }
#endif
    bool host_test=argc>1&&!strcmp(argv[1],"--host-test");
    bool net_sim_test=argc>1&&!strcmp(argv[1],"--net-sim-test");
    if(argc>1&&!strcmp(argv[1],"--net-sim-test-bench-traffic")){net_sim_test=true;probe_bench_traffic=true;}
    if(net_sim_test&&ok){
        bool sim_ok=test_network_conditions_and_flood();
        dr_online_stop();if(shutdown)shutdown();return sim_ok?0:5;
    }
    if(ok){for(int i=0;i<1000;i++){dr_online_tick();if(host_test&&!lobby_id&&!pending_call&&i%25==0&&auth_status==k_ESteamNetworkingAvailability_Current&&relay_status==k_ESteamNetworkingAvailability_Current)command=1;
        if(host_test&&private_listener_created)break;Sleep(20);}}
    bool passed=ok&&auth_status==k_ESteamNetworkingAvailability_Current&&relay_status==k_ESteamNetworkingAvailability_Current&&(!host_test||(private_listener_created&&lobby_id&&p_SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(matchmaking,lobby_id)==4));
    if(host_test&&passed){
        bool local=test_local_party();
        char file[MAX_PATH];snprintf(file,sizeof(file),"%s\\steam-lobby-test.json",save_dir);
        if(FILE *f=fopen(file,"w")){fprintf(f,"{\"four_steam_lobby_seats\":true,\"three_local_connections\":%s,\"external_peer_tested\":false}\n",local?"true":"false");fclose(f);}
        passed=local;
    }
    dr_online_stop();if(shutdown)shutdown();return passed?0:4;
}
#endif
