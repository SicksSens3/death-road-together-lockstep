// Split checks, reports and corrections (lockstep; included by online.cpp after ls_menu.h).
//
// Every frame each copy hashes the simulation (lockstep::state_hash) and keeps a copy of every live thing for the
// last 64 frames. The host compares each guest's hash with its own (ls_net.h compare), every frame.
//
// Report: on the first frame that differs, the host tells that guest which frame, and both send each other their copy
// of it. Each side writes the same report (which thing, which bytes, both values, both PCs' processors and x87
// control words) to Online Mod/split-report.txt and its log, and shows OUT OF SYNC. One player's report is enough.
//
// Correction: the host also puts a mark on its own pad a few frames ahead (the newest frame it hasn't sent yet), so
// every copy sees it at the same frame F. At the end of F the host sends its things and RNG words for F; each guest
// waits for them (about one ping) and copies in every value that differs, except memory addresses (they always differ
// between PCs, and copying one would crash). The copies then hash the same again. A thing that exists on only one
// side can't be fixed this way. There is no limit: while the copies differ, the host corrects them at most once a
// second (Gap frames apart), all run long (the first version stopped after 12, and a run that split in its first menu
// stayed split for good: zombies and loot in different places on each PC).
namespace lssync {
struct Snap{uint32_t frame=UINT32_MAX,rng=0,grng[2]{};std::vector<uint16_t> ids;std::vector<uint8_t> data;};
static Snap ring[64];
static uint32_t split_frame;      // the split being handled (0: none)
static uint32_t fix_frame;        // host: the frame of the last correction scheduled (splits up to it are covered)
static unsigned fixes,reports;
constexpr unsigned MaxReports=4;constexpr uint32_t Gap=60;
constexpr uint32_t FixMark=1u<<31; // on the host's pad: correct at the end of this frame
static bool fix_wanted;
static uint64_t warn_until;static char warn[160];static float warn_rgb[3];
static char cpu[64];
static uint32_t nudge_at;static bool nudge_read; // TEST ONLY: DRTC_TEST_NUDGE=frame moves one thing a hair on this copy

static const char *cpu_name(){
    if(!cpu[0]){DWORD n=sizeof(cpu);
        if(RegGetValueA(HKEY_LOCAL_MACHINE,"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0","ProcessorNameString",RRF_RT_REG_SZ,nullptr,cpu,&n)!=ERROR_SUCCESS)snprintf(cpu,sizeof(cpu),"unknown");
        for(char *p=cpu;*p;p++)if(*p=='\n'||*p=='\r')*p=' ';
        for(size_t l=strlen(cpu);l&&cpu[l-1]==' ';)cpu[--l]=0;}
    return cpu;
}
static void show(const char *text,float r,float g,float b,unsigned ms){
    snprintf(warn,sizeof(warn),"%s",text);warn_rgb[0]=r;warn_rgb[1]=g;warn_rgb[2]=b;warn_until=GetTickCount64()+ms;
}
static void reset(){for(auto &s:ring)s.frame=UINT32_MAX;split_frame=fix_frame=0;fixes=reports=0;fix_wanted=false;warn_until=0;}
// Readable memory this process has.
static bool pointer(uint32_t v){
    if(v<0x10000)return false;
    static uintptr_t lo,hi;if(v>=lo&&v<hi)return true;
    MEMORY_BASIC_INFORMATION mi;if(!VirtualQuery((void*)uintptr_t(v),&mi,sizeof(mi)))return false;
    if(mi.State!=MEM_COMMIT||(mi.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
    lo=uintptr_t(mi.BaseAddress);hi=lo+mi.RegionSize;return true;
}
// An address that is different on another PC: memory the process allocated (not the game's own image, which is at
// the same place on every PC, so a pointer into it can be copied as is). Things hold many small counters and flags
// that happen to be readable addresses too (0x0002005f: an id and a type), so it also has to be 4-aligned, and below
// 16 MB not a round 64 KB (packed shorts like 0x00380000 are numbers; a heap block address never is that round).
static bool heap_address(uint32_t v){
    if(v&3)return false;
    if(v>=0x400000&&v<0xb00000)return false;
    if(v<0x1000000&&!(v&0xffff))return false;
    return pointer(v);
}
// The game's static memory (.bss: 0x50c000-0xa4125c), in 4 KB pages: a correction carries the host's page hashes and
// the guest names the pages that differ in split-report.txt (where a split is, beyond the things)
constexpr uint32_t BssStart=0x50c000,BssPages=(0x53525c+0xfff)/0x1000;
static uint64_t page_hash(uint32_t page){
    uint32_t a=BssStart+page*0x1000,end=std::min<uint32_t>(a+0x1000,BssStart+0x53525c);
    uint64_t h=1469598103934665603ull;
    for(const uint32_t *w=(const uint32_t*)uintptr_t(a),*e=(const uint32_t*)uintptr_t(end);w<e;w++){h^=*w;h*=1099511628211ull;}
    return h;
}
// end of frame f, every copy: keep this frame's things
static void take(uint32_t f){
    if(!nudge_read){nudge_read=true;if(const char *v=getenv("DRTC_TEST_NUDGE"))nudge_at=uint32_t(atoi(v));}
    static const uint32_t nudge_every=getenv("DRTC_TEST_NUDGE_EVERY")?uint32_t(atoi(getenv("DRTC_TEST_NUDGE_EVERY"))):0; // TEST ONLY: and again every this many frames
    if(nudge_at&&(f==nudge_at||(nudge_every&&f>nudge_at&&(f-nudge_at)%nudge_every==0)))for(unsigned id=5;id<lockstep::ThingCount;id++){
        auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);if(!tid)continue;
        float x;memcpy(&x,t+0x2c,4);x+=.01f;memcpy(t+0x2c,&x,4);
        char m[96];snprintf(m,sizeof(m),"lockstep sync: test nudge: thing %u moved at frame %u",id,f);log_line(m);break;
    }
    // TEST ONLY: DRTC_TEST_EXTRA=frame gives this copy an extra thing (a copy of the last live non-player one in a free
    // slot); DRTC_TEST_DROP=frame frees the last live non-player thing on this copy
    static uint32_t extra_at=getenv("DRTC_TEST_EXTRA")?uint32_t(atoi(getenv("DRTC_TEST_EXTRA"))):0,drop_at=getenv("DRTC_TEST_DROP")?uint32_t(atoi(getenv("DRTC_TEST_DROP"))):0;
    if((extra_at&&f==extra_at)||(drop_at&&f==drop_at)){
        uint8_t *last=nullptr;unsigned last_id=0,free_id=0;
        for(unsigned id=1;id<lockstep::ThingCount;id++){auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint32_t w0;memcpy(&w0,t,4);
            if(!w0){if(!free_id)free_id=id;continue;}
            bool pl=false;for(int k=0;k<4;k++)if(*(uint8_t**)uintptr_t(0x9e20e8+4*k)==t)pl=true;if(!pl){last=t;last_id=id;}}
        char m[120];
        if(last&&f==drop_at){memset(last,0,lockstep::ThingSize);snprintf(m,sizeof(m),"lockstep sync: test drop: thing %u freed at frame %u",last_id,f);log_line(m);}
        if(last&&free_id&&f==extra_at){auto t=(uint8_t*)(lockstep::Things+free_id*lockstep::ThingSize);memcpy(t,last,lockstep::ThingSize);uint16_t i16=uint16_t(free_id);memcpy(t,&i16,2);
            snprintf(m,sizeof(m),"lockstep sync: test extra: thing %u copied into slot %u at frame %u",last_id,free_id,f);log_line(m);}
    }
    Snap &s=ring[f&63];s.frame=f;s.rng=*(volatile uint32_t*)lockstep::RngState;
    s.grng[0]=*(volatile uint32_t*)0x9d6280;s.grng[1]=*(volatile uint32_t*)0x9d6284;
    s.ids.clear();s.data.clear();
    for(unsigned id=1;id<lockstep::ThingCount;id++){
        auto t=(const uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);if(!tid)continue;
        s.ids.push_back(uint16_t(id));s.data.insert(s.data.end(),t,t+lockstep::ThingSize);
    }
}
// A frame's things as one message: 'L','S',kind, frame, rng, grng[2], x87 word seen, fixes, cpu[48], count, then per
// thing: id, which dwords are allocated addresses on the sender (a bit each), ThingSize bytes; a correction then has
// the number of .bss pages and their hashes. Sent in pieces of 1000 bytes
// ('L','S',PieceOp, part, parts, bytes), like the run save: the test bench's network takes at most 2 KB a message.
constexpr uint8_t SplitOp=11,ReportOp=12,PieceOp=13,FixOp=14;
constexpr unsigned Dwords=lockstep::ThingSize/4,MaskBytes=(Dwords+7)/8,Per=2+MaskBytes+lockstep::ThingSize;
constexpr size_t Head=3+4+4+8+2+4+48+2;
static std::vector<uint8_t> pieces;static uint16_t pieces_next;
static std::vector<uint8_t> fix_data;static uint32_t fix_ready=UINT32_MAX; // guest: the correction that came, for this frame
static void send_snap(int to_peer,uint32_t f,uint8_t kind){ // to_peer -1: every guest
    Snap &s=ring[f&63];if(s.frame!=f)return;
    const bool pages=kind==FixOp;
    std::vector<uint8_t> m(Head+s.ids.size()*Per+(pages?2+BssPages*8:0));
    uint8_t *b=m.data();b[0]='L';b[1]='S';b[2]=kind;size_t o=3;
    auto put=[&](const void *p,size_t n){memcpy(b+o,p,n);o+=n;};
    put(&f,4);put(&s.rng,4);put(s.grng,8);put(&lockstep::fpu_seen,2);put(&lockstep::fpu_fixes,4);
    char c[48]{};snprintf(c,sizeof(c),"%s",cpu_name());put(c,48);
    uint16_t n=uint16_t(s.ids.size());put(&n,2);
    for(size_t i=0;i<s.ids.size();i++){
        const uint8_t *t=&s.data[i*lockstep::ThingSize];uint8_t mask[MaskBytes]{};
        for(unsigned d=0;d<Dwords;d++){uint32_t v;memcpy(&v,t+d*4,4);if(heap_address(v))mask[d/8]|=uint8_t(1u<<(d%8));}
        put(&s.ids[i],2);put(mask,MaskBytes);put(t,lockstep::ThingSize);
    }
    if(pages){uint16_t np=BssPages;put(&np,2);for(uint32_t pg=0;pg<BssPages;pg++){uint64_t h=page_hash(pg);put(&h,8);}} // (now: the correction's frame)
    const size_t piece=1000,parts=(m.size()+piece-1)/piece;
    for(size_t p=0;p<parts;p++){
        size_t len=std::min(piece,m.size()-p*piece);uint8_t c2[7+1000]={'L','S',PieceOp};
        uint16_t a=uint16_t(p),z=uint16_t(parts);memcpy(c2+3,&a,2);memcpy(c2+5,&z,2);memcpy(c2+7,b+p*piece,len);
        if(to_peer<0)lsnet::send_to_guests(c2,7+len);else lsnet::send_raw(peers[to_peer],c2,7+len);
    }
}
struct Parsed{uint32_t f,rng,grng[2],fixes;uint16_t cw,count;char cpu[49];const uint8_t *things;const uint8_t *pages=nullptr;uint16_t page_count=0;};
static bool parse(const uint8_t *b,size_t n,Parsed &p){
    if(n<Head)return false;
    size_t o=3;auto get=[&](void *q,size_t len){memcpy(q,b+o,len);o+=len;};
    memset(p.cpu,0,sizeof(p.cpu));
    get(&p.f,4);get(&p.rng,4);get(p.grng,8);get(&p.cw,2);get(&p.fixes,4);get(p.cpu,48);get(&p.count,2);
    p.things=b+Head;size_t end=Head+size_t(p.count)*Per;
    if(n==end)return true;
    if(n<end+2)return false;
    memcpy(&p.page_count,b+end,2);p.pages=b+end+2;return n==end+2+size_t(p.page_count)*8;
}
static bool masked(const uint8_t *mask,unsigned d){return mask[d/8]>>(d%8)&1;}
static void write_report(const uint8_t *b,size_t n){
    Parsed p;if(!parse(b,n,p))return;
    if(reports>=MaxReports)return;reports++;
    Snap &s=ring[p.f&63];
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\..\\split-report.txt",config_dir);
    FILE *out=fopen(path,"ab");
    auto line=[&](const char *fmt,auto... a){char t[320];snprintf(t,sizeof(t),fmt,a...);if(out)fprintf(out,"%s\r\n",t);log_line(t);};
    line("lockstep split: frame %u. Me (%s): %s, x87 word %04x (%u fixes). Them (%s): %s, x87 word %04x (%u fixes)",
        p.f,hosting?"host":"guest",cpu_name(),lockstep::fpu_seen,lockstep::fpu_fixes,hosting?"guest":"host",p.cpu,p.cw,p.fixes);
    if(s.frame!=p.f){line("lockstep split: my copy of frame %u is gone (too late); no details",p.f);if(out)fclose(out);return;}
    line("lockstep split: rng mine %08x theirs %08x; run rng mine %08x %08x theirs %08x %08x; things mine %u theirs %u",
        s.rng,p.rng,s.grng[0],s.grng[1],p.grng[0],p.grng[1],unsigned(s.ids.size()),unsigned(p.count));
    unsigned shown=0,differ=0;std::vector<bool> seen(s.ids.size());
    for(unsigned i=0;i<p.count;i++){
        const uint8_t *e=p.things+i*Per;uint16_t id;memcpy(&id,e,2);const uint8_t *mask=e+2,*tb=e+2+MaskBytes;
        size_t j=0;while(j<s.ids.size()&&s.ids[j]!=id)j++;
        if(j==s.ids.size()){differ++;if(shown++<40)line("lockstep split: thing %u (type %u): only on their side",id,unsigned(*(const uint16_t*)(tb+2)));continue;}
        seen[j]=true;const uint8_t *mb=&s.data[j*lockstep::ThingSize];
        char d[260];int k=0,fields=0;
        for(unsigned w=0;w<Dwords;w++){
            uint32_t a,c;memcpy(&a,mb+w*4,4);memcpy(&c,tb+w*4,4);if(a==c||masked(mask,w)||heap_address(a))continue;
            fields++;if(fields>8||k>200)continue;
            float fa,fc;memcpy(&fa,&a,4);memcpy(&fc,&c,4);
            k+=snprintf(d+k,sizeof(d)-k," +%03x %08x/%08x",w*4,a,c);
            if(std::isfinite(fa)&&std::isfinite(fc)&&std::fabs(fa)<1e7f&&std::fabs(fa)>1e-6f)k+=snprintf(d+k,sizeof(d)-k,"(%.4f/%.4f)",fa,fc);
        }
        if(!fields)continue;
        differ++;if(shown++>=40)continue;
        float x,y;memcpy(&x,mb+0x2c,4);memcpy(&y,mb+0x30,4);
        line("lockstep split: thing %u (type %u) at %.1f,%.1f, %d values differ (mine/theirs):%s",id,unsigned(*(const uint16_t*)(mb+2)),x,y,fields,d);
    }
    for(size_t j=0;j<s.ids.size();j++)if(!seen[j]){differ++;if(shown++<40)line("lockstep split: thing %u (type %u): only on my side",s.ids[j],unsigned(*(const uint16_t*)&s.data[j*lockstep::ThingSize+2]));}
    line("lockstep split: %u things differ",differ);
    if(out)fclose(out);
}
// a player's survivor (never added or removed by a correction: the game's player slots point at them)
static bool player_thing(const uint8_t *t){for(int k=0;k<4;k++)if(*(const uint8_t* const*)uintptr_t(0x9e20e8+4*k)==t)return true;return false;}
// guest, at the marked frame: make our things the host's. Allocated addresses differ per PC: one the host has is
// turned into ours through the things we both have (the same field holding it on both sides); a thing only the host
// has is made only if every address in it can be turned into ours. A thing only we have is freed the way the game
// frees one (the whole record zeroed), which also keeps the next new things in the same slots on every PC.
static void apply_fix(){
    Parsed p;if(!parse(fix_data.data(),fix_data.size(),p))return;
    // (first, which .bss pages differ: our memory as it is now, before the correction, at the same frame as theirs)
    unsigned page_diffs=0;char pages_text[300];int pk=0;pages_text[0]=0;
    if(p.pages&&p.page_count==BssPages)for(uint32_t pg=0;pg<BssPages;pg++){
        uint64_t theirs;memcpy(&theirs,p.pages+pg*8,8);if(theirs==page_hash(pg))continue;
        page_diffs++;if(pk<260)pk+=snprintf(pages_text+pk,sizeof(pages_text)-pk," %06x",BssStart+pg*0x1000);
    }
    *(volatile uint32_t*)lockstep::RngState=p.rng;*(volatile uint32_t*)0x9d6280=p.grng[0];*(volatile uint32_t*)0x9d6284=p.grng[1];
    std::vector<std::pair<uint32_t,uint32_t>> map; // host address -> ours
    auto ours=[&](uint32_t h,uint32_t &out){if(!h){out=0;return true;}for(auto &m:map)if(m.first==h){out=m.second;return true;}return false;};
    std::vector<bool> host_has(lockstep::ThingCount);
    for(unsigned i=0;i<p.count;i++){
        const uint8_t *e=p.things+i*Per;uint16_t id;memcpy(&id,e,2);if(id==0||id>=lockstep::ThingCount)continue;
        host_has[id]=true;const uint8_t *mask=e+2,*tb=e+2+MaskBytes;
        auto t=(const uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);if(!tid)continue;
        for(unsigned w=0;w<Dwords;w++){
            uint32_t a,c,known;memcpy(&a,t+w*4,4);memcpy(&c,tb+w*4,4);
            if(masked(mask,w)&&heap_address(a)&&!ours(c,known))map.push_back({c,a});
        }
    }
    unsigned changed=0,values=0,kept=0,made=0,unmade=0,freed=0;
    for(unsigned i=0;i<p.count;i++){
        const uint8_t *e=p.things+i*Per;uint16_t id;memcpy(&id,e,2);if(id==0||id>=lockstep::ThingCount)continue;
        const uint8_t *mask=e+2,*tb=e+2+MaskBytes;
        auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);
        if(!tid){ // only the host has it: make it, if every address in it is one we know
            uint8_t rec[lockstep::ThingSize];memcpy(rec,tb,sizeof(rec));bool ok=true;
            for(unsigned w=0;w<Dwords&&ok;w++)if(masked(mask,w)){uint32_t c,o;memcpy(&c,tb+w*4,4);if(ours(c,o))memcpy(rec+w*4,&o,4);else ok=false;}
            if(ok){memcpy(t,rec,sizeof(rec));made++;}else unmade++;
            continue;
        }
        bool any=false;
        for(unsigned w=0;w<Dwords;w++){
            uint32_t a,c;memcpy(&a,t+w*4,4);memcpy(&c,tb+w*4,4);if(a==c)continue;
            if(masked(mask,w)||heap_address(a)){ // an allocated address on either side: theirs turned into ours, or ours kept
                uint32_t o;if(masked(mask,w)&&ours(c,o)&&heap_address(o)){if(o!=a){memcpy(t+w*4,&o,4);values++;any=true;}}else kept++;
                continue;
            }
            memcpy(t+w*4,&c,4);values++;any=true;
        }
        if(any)changed++;
    }
    for(unsigned id=1;id<lockstep::ThingCount;id++){
        auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);
        if(tid&&!host_has[id]&&!player_thing(t)){memset(t,0,lockstep::ThingSize);freed++;}
    }
    char t[260];snprintf(t,sizeof(t),"lockstep sync: frame %u: corrected from the host: %u values in %u things (%u allocated addresses kept), %u made, %u freed, %u only the host has that couldn't be made",
        p.f,values,changed,kept,made,freed,unmade);log_line(t);
    if(page_diffs){
        char path[MAX_PATH];snprintf(path,sizeof(path),"%s\..\split-report.txt",config_dir);
        char m[420];snprintf(m,sizeof(m),"lockstep split: frame %u: %u pages of the game's memory differ from the host's (before the correction):%s",p.f,page_diffs,pages_text);log_line(m);
        if(FILE *out=fopen(path,"ab")){fprintf(out,"%s\r\n",m);fclose(out);}
    }
}
// TEST ONLY (DRTC_TEST_BSS_DUMP=1): the game's .bss as it is now, to profile_n/.../bss_<frame>.bin
static void dump_bss(uint32_t f){
    static const bool on=getenv("DRTC_TEST_BSS_DUMP")!=nullptr;if(!on)return;
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s\\bss_%u.bin",save_dir,f);
    if(FILE *o=fopen(path,"wb")){fwrite((const void*)uintptr_t(BssStart),1,0x53525c,o);fclose(o);}
}
// end of frame f, every copy, after take(f): the correction, if the host marked this frame
static void fix_point(uint32_t f,bool marked){
    if(static const uint32_t every=getenv("DRTC_TEST_BSS_EVERY")?uint32_t(atoi(getenv("DRTC_TEST_BSS_EVERY"))):0;every&&f%every==0)dump_bss(f);
    if(!marked)return;
    dump_bss(f);
    if(hosting){send_snap(-1,f,FixOp);fixes++;split_frame=0;}
    else{
        uint64_t start=GetTickCount64();
        while(fix_ready!=f&&GetTickCount64()-start<5000&&!lsnet::over){lsnet::pump();Sleep(0);}
        if(fix_ready!=f){log_line("lockstep sync: the host's correction didn't come");split_frame=0;return;}
        apply_fix();take(f);fixes++;split_frame=0;
        char w[80];snprintf(w,sizeof(w),"lockstep sync: frame %u: waited %u ms for the host's correction",f,unsigned(GetTickCount64()-start));log_line(w);
    }
    if(fixes<=3){char t[120];snprintf(t,sizeof(t),"Back in sync (corrected at frame %u)",f);show(t,.45f,1,.5f,2500);}
}
// host: player k's hash for frame f differs from ours
static void host_split(int k,uint32_t f){
    if(f<=fix_frame+(fix_frame?Gap:0)||split_frame)return; // (frames before a scheduled correction: it covers them; then a second's rest)
    split_frame=f;
    if(reports<MaxReports){uint8_t m[7]={'L','S',SplitOp};memcpy(m+3,&f,4);lsnet::send_raw(peers[k-1],m,7);send_snap(k-1,f,ReportOp);}
    fix_wanted=true;
    if(fixes<3){char t[120];snprintf(t,sizeof(t),"Out of sync at frame %u: correcting...",f);show(t,1,.75f,.3f,2500);}
}
// host, after storing its pad for frame g (the newest, not sent yet): mark it if a correction is wanted
static void mark(lockstep::Pad &pad,uint32_t g){
    if(!fix_wanted)return;fix_wanted=false;fix_frame=g;pad.buttons|=FixMark;
    char t[96];snprintf(t,sizeof(t),"lockstep sync: correction scheduled at frame %u",g);log_line(t);
}
static void receive(int from,const uint8_t *b,size_t n){
    if(b[2]==SplitOp){ // guest: the host saw our hash differ at this frame
        if(hosting||n!=7)return;uint32_t f;memcpy(&f,b+3,4);
        split_frame=f;send_snap(0,f,ReportOp);
        char t[120];snprintf(t,sizeof(t),"Out of sync at frame %u: correcting...",f);show(t,1,.75f,.3f,4000);
    }else if(b[2]==PieceOp&&n>7){ // (reliable and in order: part 0 starts a new message)
        uint16_t a,z;memcpy(&a,b+3,2);memcpy(&z,b+5,2);
        if(a==0){pieces.clear();pieces_next=0;}
        if(a!=pieces_next||a>=z)return;
        pieces.insert(pieces.end(),b+7,b+n);pieces_next++;
        if(pieces_next!=z||pieces.size()<Head)return;
        if(pieces[2]==ReportOp)write_report(pieces.data(),pieces.size());
        else if(pieces[2]==FixOp&&!hosting){fix_data=pieces;uint32_t f;memcpy(&f,pieces.data()+3,4);fix_ready=f;}
    }
    (void)from;
}
static void draw(){
    if(!warn_until||GetTickCount64()>warn_until)return;
    uint8_t saved[96];memcpy(saved,(void*)0x4d10c0,sizeof(saved));
    const float w=FN(0x404e00,float,void)(),u=*(float*)0x4d14ac;
    lsmenu::text(warn,w*.5f,6*u,u,warn_rgb[0],warn_rgb[1],warn_rgb[2],1);
    memcpy((void*)0x4d10c0,saved,sizeof(saved));FN(0x47c7d0,void,void)();
}
}
static void ls_sync_take(uint32_t f){lssync::take(f);}
static void ls_sync_fix_point(uint32_t f,bool marked){lssync::fix_point(f,marked);}
static void ls_sync_mark(lockstep::Pad &pad,uint32_t g){lssync::mark(pad,g);}
static void ls_sync_split(int k,uint32_t f){lssync::host_split(k,f);}
static void ls_sync_receive(int from,const uint8_t *b,size_t n){lssync::receive(from,b,n);}
static void ls_sync_reset(){lssync::reset();}
