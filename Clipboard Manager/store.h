// Grouped storage: one file per type, each a list of records [Rec header][CLP1 blob]
enum { G_TEXT=0, G_IMAGE=1, G_FILES=2, G_COUNT=3, G_PIN=3 };
static const wchar_t* GNAME[G_COUNT+1]={L"Text.clip",L"Images.clip",L"Files.clip",L"Pinned.clip"};
static const DWORD REC_MAGIC=0x43455243; // "CREC"
struct Rec { DWORD magic,size; ULONGLONG id,time; };
static int GroupOf(DWORD kind){ return kind==K_IMAGE?G_IMAGE:kind==K_FILES?G_FILES:G_TEXT; }
static std::wstring GPath(int g){ return g_dir+L"\\"+GNAME[g]; }
static ULONGLONG Now(){ FILETIME t; GetSystemTimeAsFileTime(&t); return ((ULONGLONG)t.dwHighDateTime<<32)|t.dwLowDateTime; }
// the offset travels with the call: one system call instead of seek + read
static OVERLAPPED At(ULONGLONG off){ OVERLAPPED o={}; o.Offset=(DWORD)off; o.OffsetHigh=(DWORD)(off>>32); return o; }
static bool RdAt(HANDLE h,ULONGLONG off,void* p,DWORD n){
    OVERLAPPED o=At(off); DWORD d=0; return ReadFile(h,p,n,&d,&o)&&d==n;
}
static bool WrAt(HANDLE h,ULONGLONG off,const void* p,DWORD n){
    OVERLAPPED o=At(off); DWORD d=0; return WriteFile(h,p,n,&d,&o)&&d==n;
}
static bool g_dirty=true;  // the item list must be read again
static bool g_batch=false; // many reads in a row: keep one handle per group open
static HANDLE g_rd[G_COUNT+1];
static HANDLE GOpen(int g,bool write){
    if(write) g_dirty=true;
    return CreateFileW(GPath(g).c_str(),write?GENERIC_READ|GENERIC_WRITE:GENERIC_READ,FILE_SHARE_READ,NULL,
                       write?OPEN_ALWAYS:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
}
// reads the next complete record header; false at the end or at a damaged tail
static bool Next(HANDLE h,ULONGLONG off,ULONGLONG end,Rec& r){
    return off+sizeof r<=end&&RdAt(h,off,&r,sizeof r)&&r.magic==REC_MAGIC&&r.size<=end-off-sizeof r;
}
static ULONGLONG Len(HANDLE h){ LARGE_INTEGER n={}; GetFileSizeEx(h,&n); return n.QuadPart; }
// 'off' is a hint: it is checked first, then the file is searched
static bool Find(HANDLE h,ULONGLONG id,ULONGLONG& off,Rec& r){
    ULONGLONG end=Len(h);
    if(Next(h,off,end,r)&&r.id==id) return true;
    for(off=0;Next(h,off,end,r);off+=sizeof r+r.size) if(r.id==id) return true;
    return false;
}
static bool ReadClip(int g,ULONGLONG id,ULONGLONG off,Bytes& b,DWORD limit){
    HANDLE h=g_batch&&g_rd[g]?g_rd[g]:GOpen(g,false); if(h==INVALID_HANDLE_VALUE) return false;
    if(g_batch) g_rd[g]=h;
    Rec r; bool ok=Find(h,id,off,r);
    if(ok){ b.resize(std::min(r.size,limit)); ok=RdAt(h,off+sizeof r,b.data(),(DWORD)b.size()); }
    if(!g_batch) CloseHandle(h); return ok;
}
// appends at the end of the last good record, so a half-written tail is overwritten
static bool Append(int g,ULONGLONG id,ULONGLONG time,const Bytes& blob){
    HANDLE h=GOpen(g,true); if(h==INVALID_HANDLE_VALUE) return false;
    ULONGLONG off=0,end=Len(h); Rec r;
    while(Next(h,off,end,r)) off+=sizeof r+r.size;
    Rec n={REC_MAGIC,(DWORD)blob.size(),id,time};
    bool ok=WrAt(h,off,&n,sizeof n)&&WrAt(h,off+sizeof n,blob.data(),n.size);
    LARGE_INTEGER l; l.QuadPart=ok?off+sizeof n+n.size:off;
    SetFilePointerEx(h,l,NULL,FILE_BEGIN); SetEndOfFile(h); FlushFileBuffers(h);
    CloseHandle(h); return ok;
}
// move to top
static bool Touch(int g,ULONGLONG id){
    HANDLE h=GOpen(g,true); if(h==INVALID_HANDLE_VALUE) return false;
    ULONGLONG off=0,t=Now(); Rec r;
    bool ok=Find(h,id,off,r)&&WrAt(h,off+16,&t,8);
    CloseHandle(h); return ok;
}
// rewrites a group file without the given records (temp file, then swap, so a crash loses nothing)
static bool Remove(int g,const std::vector<ULONGLONG>& ids){
    if(ids.empty()) return true;
    HANDLE h=GOpen(g,false); if(h==INVALID_HANDLE_VALUE) return false;
    std::wstring tmp=GPath(g)+L".tmp";
    HANDLE o=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    bool ok=o!=INVALID_HANDLE_VALUE; ULONGLONG off=0,out=0,end=Len(h); Rec r; Bytes b;
    for(;ok&&Next(h,off,end,r);off+=sizeof r+r.size){
        if(std::find(ids.begin(),ids.end(),r.id)!=ids.end()) continue;
        b.resize(sizeof r+r.size);
        ok=RdAt(h,off,b.data(),(DWORD)b.size())&&WrAt(o,out,b.data(),(DWORD)b.size()); out+=b.size();
    }
    if(ok) ok=FlushFileBuffers(o);
    CloseHandle(h); if(o!=INVALID_HANDLE_VALUE) CloseHandle(o);
    if(ok) ok=MoveFileExW(tmp.c_str(),GPath(g).c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
    if(!ok) DeleteFileW(tmp.c_str());
    g_dirty=true;
    return ok;
}
static void EndBatch(){
    g_batch=false; for(HANDLE& h:g_rd){ if(h) CloseHandle(h); h=NULL; }
}
static bool Exists(int g,ULONGLONG id){
    HANDLE h=GOpen(g,false); if(h==INVALID_HANDLE_VALUE) return false;
    ULONGLONG off=0; Rec r; bool ok=Find(h,id,off,r); CloseHandle(h); return ok;
}
// moves the old one-file-per-clip history (items\*.clip) into the group files
static void Migrate(){
    std::wstring dir=g_dir+L"\\items\\";
    WIN32_FIND_DATAW fd; HANDLE f=FindFirstFileW((dir+L"*.clip").c_str(),&fd);
    if(f!=INVALID_HANDLE_VALUE){
        do{
            std::wstring p=dir+fd.cFileName;
            wchar_t* stop; ULONGLONG id=wcstoull(fd.cFileName,&stop,16);
            if(stop!=fd.cFileName+16||fd.nFileSizeHigh||fd.nFileSizeLow<16||fd.nFileSizeLow>200u*1024*1024) continue;
            HANDLE h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
            if(h==INVALID_HANDLE_VALUE) continue;
            Bytes b(fd.nFileSizeLow); bool ok=RdAt(h,0,b.data(),fd.nFileSizeLow); CloseHandle(h);
            if(!ok||memcmp(b.data(),"CLP1",4)) continue;
            int g=GroupOf(((DWORD*)b.data())[1]);
            ULONGLONG t=((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime<<32)|fd.ftLastWriteTime.dwLowDateTime;
            // the old file is deleted only after its copy is safely stored
            if(Exists(g,id)||Append(g,id,t,b)) DeleteFileW(p.c_str());
        }while(FindNextFileW(f,&fd));
        FindClose(f);
    }
    RemoveDirectoryW((g_dir+L"\\items").c_str()); // only succeeds when empty
}
