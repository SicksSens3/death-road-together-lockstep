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
// side can't be fixed this way; after MaxFixes corrections in a run the warning stays up instead.
namespace lssync {
struct Snap{uint32_t frame=UINT32_MAX,rng=0,grng[2]{};std::vector<uint16_t> ids;std::vector<uint8_t> data;};
static Snap ring[64];
static uint32_t split_frame;      // the split being handled (0: none)
static uint32_t fix_frame;        // host: the frame of the last correction scheduled (splits up to it are covered)
static unsigned fixes,reports;
constexpr unsigned MaxFixes=12,MaxReports=4;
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
// A memory address on this PC (a pointer): readable memory the process has. Floats and counters almost never are.
static bool pointer(uint32_t v){
    if(v<0x10000)return false;
    static uintptr_t lo,hi;if(v>=lo&&v<hi)return true;
    MEMORY_BASIC_INFORMATION mi;if(!VirtualQuery((void*)uintptr_t(v),&mi,sizeof(mi)))return false;
    if(mi.State!=MEM_COMMIT||(mi.Protect&(PAGE_NOACCESS|PAGE_GUARD)))return false;
    lo=uintptr_t(mi.BaseAddress);hi=lo+mi.RegionSize;return true;
}
// end of frame f, every copy: keep this frame's things
static void take(uint32_t f){
    if(!nudge_read){nudge_read=true;if(const char *v=getenv("DRTC_TEST_NUDGE"))nudge_at=uint32_t(atoi(v));}
    if(nudge_at&&f==nudge_at)for(unsigned id=5;id<lockstep::ThingCount;id++){
        auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);if(!tid)continue;
        float x;memcpy(&x,t+0x2c,4);x+=.01f;memcpy(t+0x2c,&x,4);
        char m[96];snprintf(m,sizeof(m),"lockstep sync: test nudge: thing %u moved at frame %u",id,f);log_line(m);break;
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
// thing: id, which dwords are addresses on the sender (a bit each), ThingSize bytes. Sent in pieces of 1000 bytes
// ('L','S',PieceOp, part, parts, bytes), like the run save: the test bench's network takes at most 2 KB a message.
constexpr uint8_t SplitOp=11,ReportOp=12,PieceOp=13,FixOp=14;
constexpr unsigned Dwords=lockstep::ThingSize/4,MaskBytes=(Dwords+7)/8,Per=2+MaskBytes+lockstep::ThingSize;
constexpr size_t Head=3+4+4+8+2+4+48+2;
static std::vector<uint8_t> pieces;static uint16_t pieces_next;
static std::vector<uint8_t> fix_data;static uint32_t fix_ready=UINT32_MAX; // guest: the correction that came, for this frame
static void send_snap(int to_peer,uint32_t f,uint8_t kind){ // to_peer -1: every guest
    Snap &s=ring[f&63];if(s.frame!=f)return;
    std::vector<uint8_t> m(Head+s.ids.size()*Per);
    uint8_t *b=m.data();b[0]='L';b[1]='S';b[2]=kind;size_t o=3;
    auto put=[&](const void *p,size_t n){memcpy(b+o,p,n);o+=n;};
    put(&f,4);put(&s.rng,4);put(s.grng,8);put(&lockstep::fpu_seen,2);put(&lockstep::fpu_fixes,4);
    char c[48]{};snprintf(c,sizeof(c),"%s",cpu_name());put(c,48);
    uint16_t n=uint16_t(s.ids.size());put(&n,2);
    for(size_t i=0;i<s.ids.size();i++){
        const uint8_t *t=&s.data[i*lockstep::ThingSize];uint8_t mask[MaskBytes]{};
        for(unsigned d=0;d<Dwords;d++){uint32_t v;memcpy(&v,t+d*4,4);if(pointer(v))mask[d/8]|=uint8_t(1u<<(d%8));}
        put(&s.ids[i],2);put(mask,MaskBytes);put(t,lockstep::ThingSize);
    }
    const size_t piece=1000,parts=(m.size()+piece-1)/piece;
    for(size_t p=0;p<parts;p++){
        size_t len=std::min(piece,m.size()-p*piece);uint8_t c2[7+1000]={'L','S',PieceOp};
        uint16_t a=uint16_t(p),z=uint16_t(parts);memcpy(c2+3,&a,2);memcpy(c2+5,&z,2);memcpy(c2+7,b+p*piece,len);
        if(to_peer<0)lsnet::send_to_guests(c2,7+len);else lsnet::send_raw(peers[to_peer],c2,7+len);
    }
}
struct Parsed{uint32_t f,rng,grng[2],fixes;uint16_t cw,count;char cpu[49];const uint8_t *things;};
static bool parse(const uint8_t *b,size_t n,Parsed &p){
    if(n<Head)return false;
    size_t o=3;auto get=[&](void *q,size_t len){memcpy(q,b+o,len);o+=len;};
    memset(p.cpu,0,sizeof(p.cpu));
    get(&p.f,4);get(&p.rng,4);get(p.grng,8);get(&p.cw,2);get(&p.fixes,4);get(p.cpu,48);get(&p.count,2);
    p.things=b+Head;return n==Head+size_t(p.count)*Per;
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
            uint32_t a,c;memcpy(&a,mb+w*4,4);memcpy(&c,tb+w*4,4);if(a==c||masked(mask,w)||pointer(a))continue;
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
// guest, at the marked frame: copy in the host's values
static void apply_fix(){
    Parsed p;if(!parse(fix_data.data(),fix_data.size(),p))return;
    *(volatile uint32_t*)lockstep::RngState=p.rng;*(volatile uint32_t*)0x9d6280=p.grng[0];*(volatile uint32_t*)0x9d6284=p.grng[1];
    unsigned changed=0,values=0,missing=0;std::vector<bool> host_has(lockstep::ThingCount);
    for(unsigned i=0;i<p.count;i++){
        const uint8_t *e=p.things+i*Per;uint16_t id;memcpy(&id,e,2);if(id==0||id>=lockstep::ThingCount)continue;
        host_has[id]=true;const uint8_t *mask=e+2,*tb=e+2+MaskBytes;
        auto t=(uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);
        if(!tid){missing++;continue;} // (only the host has it: can't be made from here)
        bool any=false;
        for(unsigned w=0;w<Dwords;w++){
            uint32_t a,c;memcpy(&a,t+w*4,4);memcpy(&c,tb+w*4,4);
            if(a==c||masked(mask,w)||pointer(a))continue;
            memcpy(t+w*4,&c,4);values++;any=true;
        }
        if(any)changed++;
    }
    unsigned extra=0;for(unsigned id=1;id<lockstep::ThingCount;id++){auto t=(const uint8_t*)(lockstep::Things+id*lockstep::ThingSize);uint16_t tid;memcpy(&tid,t,2);if(tid&&!host_has[id])extra++;}
    char t[200];snprintf(t,sizeof(t),"lockstep sync: frame %u: corrected from the host: %u values in %u things (only the host has %u, only I have %u)",p.f,values,changed,missing,extra);log_line(t);
}
// end of frame f, every copy, after take(f): the correction, if the host marked this frame
static void fix_point(uint32_t f,bool marked){
    if(!marked)return;
    if(hosting){send_snap(-1,f,FixOp);fixes++;split_frame=0;}
    else{
        uint64_t start=GetTickCount64();
        while(fix_ready!=f&&GetTickCount64()-start<5000&&!lsnet::over){lsnet::pump();Sleep(0);}
        if(fix_ready!=f){log_line("lockstep sync: the host's correction didn't come");return;}
        apply_fix();take(f);fixes++;split_frame=0;
    }
    char t[120];snprintf(t,sizeof(t),"Back in sync (corrected at frame %u)",f);show(t,.45f,1,.5f,4000);
}
// host: player k's hash for frame f differs from ours
static void host_split(int k,uint32_t f){
    if(f<=fix_frame||split_frame)return; // (frames before a scheduled correction: it covers them)
    split_frame=f;
    if(reports<MaxReports){uint8_t m[7]={'L','S',SplitOp};memcpy(m+3,&f,4);lsnet::send_raw(peers[k-1],m,7);send_snap(k-1,f,ReportOp);}
    if(fixes<MaxFixes){fix_wanted=true;char t[120];snprintf(t,sizeof(t),"Out of sync at frame %u: correcting...",f);show(t,1,.75f,.3f,4000);}
    else{char t[160];snprintf(t,sizeof(t),"OUT OF SYNC at frame %u (too many corrections). Report: split-report.txt in the Online Mod folder",f);show(t,1,.3f,.25f,12000);}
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
