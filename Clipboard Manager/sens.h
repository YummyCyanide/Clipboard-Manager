// Sensitive clips: deleted from the history and the pins 30 minutes after being marked
// Sensitive.dat holds only {clip id, deadline} pairs, so the deadlines survive a restart
static const ULONGLONG SENS_LIFE=30*60*10000000ULL;
struct Sens { ULONGLONG id,until; };
static std::vector<Sens> g_sens;
static void SensPurge(); // main.cpp: deletes what is due and sets the next check
static std::wstring SensPath(){ return g_dir+L"\\Sensitive.dat"; }
static bool IsSens(ULONGLONG id){
    for(auto& s:g_sens) if(s.id==id) return true;
    return false;
}
static void SensWrite(){
    std::wstring tmp=SensPath()+L".tmp";
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h==INVALID_HANDLE_VALUE) return;
    DWORD n=(DWORD)(g_sens.size()*sizeof(Sens));
    bool ok=!n||WrAt(h,0,g_sens.data(),n);
    CloseHandle(h);
    if(ok) MoveFileExW(tmp.c_str(),SensPath().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
static void SensLoad(){
    HANDLE h=CreateFileW(SensPath().c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE) return;
    g_sens.resize((size_t)(Len(h)/sizeof(Sens)));
    if(!g_sens.empty()&&!RdAt(h,0,g_sens.data(),(DWORD)(g_sens.size()*sizeof(Sens)))) g_sens.clear();
    CloseHandle(h);
}
// on: starts the 30 minutes (an already running deadline is kept); off: forgets it
static void SensSet(ULONGLONG id,bool on){
    for(size_t i=0;i<g_sens.size();i++) if(g_sens[i].id==id){
        if(!on){ g_sens.erase(g_sens.begin()+i); SensWrite(); }
        return;
    }
    if(on){ g_sens.push_back({id,Now()+SENS_LIFE}); SensWrite(); }
}
