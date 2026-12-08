// CHECK GAME FILES (Death Road Together): which of this PC's game files make its online fingerprint differ.
//
// Every release ships Online Mod/expected-files.txt (tools/expected_files.py): each file the fingerprint covers,
// with its SHA-256, taken from a clean install of that release. Here we hash our own files with the same rules
// as the launcher (Online-Inventory -Runtime [-Installed] in Online Mod/Sync Online.ps1), rebuild the fingerprint
// to prove we read the same set, and name what is extra, missing or changed. Nothing is uploaded: the result is
// shown on screen and written to Online Mod/game-files-check.txt.
// Runs when a join fails because the game files differ, and from EXTRA > CHECK GAME FILES.
namespace filecheck {
struct File{std::string path,hash;};
static volatile LONG state; // 0 not run, 1 running, 2 done
static std::vector<std::string> findings;  // "Extra: ...", "Missing: ...", "Changed: ..."
static char summary[200];
static bool verified;      // our list gives the launcher's fingerprint
static std::string utf8(const wchar_t *w){
    int n=WideCharToMultiByte(CP_UTF8,0,w,-1,nullptr,0,nullptr,nullptr);std::string s(n>0?n-1:0,'\0');
    if(n>1)WideCharToMultiByte(CP_UTF8,0,w,-1,&s[0],n,nullptr,nullptr);return s;
}
static std::wstring wide(const std::string &s){
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);std::wstring w(n>0?n-1:0,L'\0');
    if(n>1)MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,&w[0],n);return w;
}
static void hex(const uint8_t *b,size_t n,char *out){for(size_t i=0;i<n;i++)snprintf(out+2*i,3,"%02x",b[i]);}
static bool sha256(const void *data,size_t size,const std::wstring *file,char (&out)[65]){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE h=nullptr;bool ok=false;uint8_t digest[32];
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    if(BCryptCreateHash(alg,&h,nullptr,0,nullptr,0,0)>=0){
        ok=true;
        if(file){
            HANDLE f=CreateFileW(file->c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
            if(f==INVALID_HANDLE_VALUE)ok=false;
            else{static uint8_t block[1<<16];DWORD got=0;
                while(ok&&ReadFile(f,block,sizeof(block),&got,nullptr)&&got)ok=BCryptHashData(h,block,got,0)>=0;
                CloseHandle(f);}
        }else ok=BCryptHashData(h,(PUCHAR)data,ULONG(size),0)>=0;
        ok=ok&&BCryptFinishHash(h,digest,sizeof(digest),0)>=0;
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg,0);
    if(ok)hex(digest,32,out);return ok;
}
static void walk(const std::wstring &root,const std::wstring &dir,std::vector<std::string> &out){
    WIN32_FIND_DATAW d;HANDLE f=FindFirstFileW((root+L"\\"+dir+L"\\*").c_str(),&d);if(f==INVALID_HANDLE_VALUE)return;
    do{
        if(!wcscmp(d.cFileName,L".")||!wcscmp(d.cFileName,L".."))continue;
        if(d.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)continue;
        std::wstring rel=dir+L"\\"+d.cFileName;
        if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)walk(root,rel,out);
        else{std::string r=utf8(rel.c_str());for(auto &c:r)if(c=='\\')c='/';if(r!="deathforth/mods/display.df")out.push_back(r);}
    }while(FindNextFileW(f,&d));
    FindClose(f);
}
static bool exists(const std::wstring &p){DWORD a=GetFileAttributesW(p.c_str());return a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY);}
// our files, as the launcher lists them (installed: prog.exe is the Steam stub and drtc-game.exe the game)
static std::vector<File> ours(const std::wstring &root){
    const bool installed=exists(root+L"\\drtc-game.exe");
    std::vector<std::string> list;
    for(const wchar_t *top:{L"data",L"deathforth",L"gfx"})walk(root,top,list);
    std::vector<std::string> names={"prog.exe","steam_api.dll","steam_wrapper.dll","SDL2.dll","SDL2_mixer.dll","smpeg2.dll"};
    for(const char *n:{"dr_rare_unlocks.dll","steam_appid.txt"})if(exists(root+L"\\"+wide(n)))names.push_back(n);
    WIN32_FIND_DATAW d;HANDLE f=FindFirstFileW((root+L"\\*").c_str(),&d);
    if(f!=INVALID_HANDLE_VALUE){do{
        if(d.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)continue;
        std::string n=utf8(d.cFileName);if(installed&&n=="drtc-game.exe")continue;
        size_t dot=n.rfind('.');std::string ext=dot==std::string::npos?"":n.substr(dot);for(auto &c:ext)c=char(tolower(c));
        if((ext==".dll"||ext==".exe")&&n!="dr_online.dll"&&n!="online-probe.exe"&&std::find(names.begin(),names.end(),n)==names.end())names.push_back(n);
    }while(FindNextFileW(f,&d));FindClose(f);}
    for(const char *n:{"dr_online.dll","online-probe.exe","online-content.dat"})names.push_back(n);
    list.insert(list.end(),names.begin(),names.end());
    std::sort(list.begin(),list.end()); // byte order of UTF-8 = code point order, like the launcher's ordinal sort
    std::vector<File> out;
    for(auto &p:list){
        std::string disk=installed&&p=="prog.exe"?"drtc-game.exe":p;for(auto &c:disk)if(c=='/')c='\\';
        char h[65]="";std::wstring path=root+L"\\"+wide(disk);if(!sha256(nullptr,0,&path,h))snprintf(h,sizeof(h),"unreadable");
        out.push_back({p,h});
    }
    return out;
}
static std::string mod_folder(){return std::string(config_dir)+"\\..";}
static DWORD WINAPI run(void*){
    std::vector<std::string> found;bool ok_list=false;char exp_version[32]="?";
    auto mine=ours(wide(game_dir));
    std::string joined;for(size_t i=0;i<mine.size();i++){if(i)joined+='\n';joined+=mine[i].path+"="+mine[i].hash;}
    char fp[65]="";sha256(joined.data(),joined.size(),nullptr,fp);
    verified=dr_content_fingerprint_hex[0]&&!strcmp(fp,dr_content_fingerprint_hex);
    std::vector<File> want;
    if(FILE *f=_wfopen(wide(mod_folder()+"\\expected-files.txt").c_str(),L"rb")){
        char line[1024];
        while(fgets(line,sizeof(line),f)){
            size_t n=strlen(line);while(n&&(line[n-1]=='\n'||line[n-1]=='\r'))line[--n]=0;
            if(!strncmp(line,"#version=",9)){snprintf(exp_version,sizeof(exp_version),"%s",line+9);continue;}
            if(line[0]=='#'||!n)continue;
            char *eq=strrchr(line,'=');if(!eq)continue;*eq=0;want.push_back({line,eq+1});
        }
        fclose(f);ok_list=!want.empty();
    }
    if(ok_list){
        size_t i=0,j=0;
        while(i<mine.size()||j<want.size()){
            int c=i>=mine.size()?1:j>=want.size()?-1:strcmp(mine[i].path.c_str(),want[j].path.c_str());
            if(c<0){found.push_back("Extra: "+mine[i].path);i++;}
            else if(c>0){found.push_back("Missing: "+want[j].path);j++;}
            else{if(mine[i].hash!=want[j].hash)found.push_back("Changed: "+mine[i].path);i++;j++;}
        }
    }
    findings=found;
    if(!ok_list)snprintf(summary,sizeof(summary),"Can't check: Online Mod\\expected-files.txt is missing. Reinstall the mod.");
    else if(found.empty())snprintf(summary,sizeof(summary),verified?"All game files are correct for %s.":"All game files are correct for %s (fingerprint not confirmed).",exp_version);
    else snprintf(summary,sizeof(summary),"%u game file%s not right for %s. Fix: delete extra files, then Steam > Verify integrity, then run the installer.",unsigned(found.size()),found.size()==1?" is":"s are",exp_version);
    if(FILE *f=_wfopen(wide(mod_folder()+"\\game-files-check.txt").c_str(),L"wb")){
        fprintf(f,"Death Road Together: CHECK GAME FILES\r\n%s\r\nYour fingerprint: %.8s (the launcher's: %.8s)\r\n\r\n",summary,fp,dr_content_fingerprint_hex);
        for(auto &s:found)fprintf(f,"%s\r\n",s.c_str());
        fclose(f);
    }
    {char t[260];snprintf(t,sizeof(t),"file check: %s (%u files, fingerprint %s)",summary,unsigned(mine.size()),verified?"confirmed":"NOT confirmed");log_line(t);}
    for(size_t k=0;k<found.size()&&k<40;k++){std::string t="file check: "+found[k];log_line(t.c_str());}
    InterlockedExchange(&state,2);
    return 0;
}
static void start(){
    if(InterlockedCompareExchange(&state,1,0)==1)return; // (running)
    InterlockedExchange(&state,1);
    if(HANDLE t=CreateThread(nullptr,0,run,nullptr,0,nullptr))CloseHandle(t);else InterlockedExchange(&state,0);
}
static bool done(){return state==2;}
static void again(){if(state!=1){state=0;start();}}
}
