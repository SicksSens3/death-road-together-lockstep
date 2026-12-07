#pragma once
// Death Road Together, lockstep version: every PC runs the real game; only the players' pads travel.
// This file: patching prog.exe's imports (SDL2, msvcrt) from inside the process, the hook point for the lockstep
// clock, the fake controllers and the frame end (ported from the Rust proxy, src/*.rs in this repo's history).
// Included by online.cpp after log_line.
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
namespace lockstep {

// The slot in prog.exe's import table for dll!name (case-insensitive DLL name), or null.
inline void **import_slot(const char *dll,const char *name){
    auto base=(uint8_t*)GetModuleHandleA(nullptr);
    auto dos=(IMAGE_DOS_HEADER*)base;auto nt=(IMAGE_NT_HEADERS32*)(base+dos->e_lfanew);
    auto &dir=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if(!dir.VirtualAddress)return nullptr;
    for(auto d=(IMAGE_IMPORT_DESCRIPTOR*)(base+dir.VirtualAddress);d->Name;d++){
        if(_stricmp((const char*)(base+d->Name),dll))continue;
        auto names=(IMAGE_THUNK_DATA32*)(base+(d->OriginalFirstThunk?d->OriginalFirstThunk:d->FirstThunk));
        auto slots=(void**)(base+d->FirstThunk);
        for(int i=0;names[i].u1.AddressOfData;i++){
            if(IMAGE_SNAP_BY_ORDINAL32(names[i].u1.Ordinal))continue;
            auto by=(IMAGE_IMPORT_BY_NAME*)(base+names[i].u1.AddressOfData);
            if(!strcmp((const char*)by->Name,name))return &slots[i];
        }
    }
    return nullptr;
}
// Point dll!name at ours; returns what was there (the real function, or whatever hook came first), or null.
inline void *patch_import(const char *dll,const char *name,void *ours){
    void **slot=import_slot(dll,name);if(!slot)return nullptr;
    DWORD old;if(!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old))return nullptr;
    void *was=*slot;*slot=ours;VirtualProtect(slot,sizeof(void*),old,&old);
    FlushInstructionCache(GetCurrentProcess(),slot,sizeof(void*));
    return was;
}
// "module+offset" for an address (which DLL an import slot points into).
inline void where(const void *p,char *out,size_t n){
    HMODULE m=nullptr;char path[MAX_PATH]="?";
    if(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)p,&m))
        GetModuleFileNameA(m,path,sizeof(path));
    const char *file=strrchr(path,'\\');file=file?file+1:path;
    snprintf(out,n,"%s+%lx",file,(unsigned long)((uintptr_t)p-(uintptr_t)m));
}

}
