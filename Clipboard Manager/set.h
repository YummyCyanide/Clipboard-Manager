// Stage 5: settings, history limit, auto-start, excluded apps, theme
static HWND g_set,g_cPrev,g_cRun,g_cDark,g_cStay,g_cWarn,g_eMax,g_box[3];
static WORD g_new[3];
static WNDPROC g_oldBox;
static int g_max=1000,g_maximg=0; // 0 = no limit
static HWND g_eImg,g_eDays,g_eImgDays,g_pick;
static HWND g_cDays,g_cImgDays;
static int g_days=30,g_imgdays=7; // auto delete after N days
static bool g_daysOn=false,g_imgdaysOn=false;
static ULONGLONG g_checked=0; // time of the last auto delete check
static HWND g_cRep,g_cHours;
// clips offered by Quick paste older / newer: one bit each for Text, Image, Files, Code, Link
static const int PASTE_KINDS=5,PASTE_ALL=(1<<PASTE_KINDS)-1;
static int g_kinds=PASTE_ALL,g_newKinds=PASTE_ALL; // in use, and chosen but not yet saved
static const wchar_t* RUN=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static std::wstring Ini(){ return g_dir+L"\\settings.ini"; }
static void IniSet(const wchar_t* k,const std::wstring& v){ WritePrivateProfileStringW(L"Settings",k,v.c_str(),Ini().c_str()); }
static const wchar_t* KEYNAME[3]={L"KeyOpen",L"KeyOlder",L"KeyNewer"};
static int g_theme=0; // 0 Light, 1 Dark, 2 System (follows Windows)
static bool SystemDark(){
    DWORD light=1,n=sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,NULL,&light,&n);
    return light==0;
}
static void ApplyTheme(){
    g_dark=g_theme==1||(g_theme==2&&SystemDark());
    if(g_brush) DeleteObject(g_brush);
    g_brush=CreateSolidBrush(BG());
    HMODULE d=LoadLibraryW(L"dwmapi.dll"),u=LoadLibraryW(L"uxtheme.dll");
    typedef HRESULT (WINAPI *Attr)(HWND,DWORD,LPCVOID,DWORD);
    typedef HRESULT (WINAPI *Theme)(HWND,LPCWSTR,LPCWSTR);
    Attr a=d?(Attr)(void*)GetProcAddress(d,"DwmSetWindowAttribute"):NULL;
    Theme t=u?(Theme)(void*)GetProcAddress(u,"SetWindowTheme"):NULL;
    BOOL on=g_dark;
    if(a){ a(g_win,20,&on,sizeof on); a(g_prev,20,&on,sizeof on); if(g_about) a(g_about,20,&on,sizeof on); }
    Border(g_win); Border(g_prev);
    if(t){ t(g_list,g_dark?L"DarkMode_Explorer":L"Explorer",NULL); t(g_pedit,g_dark?L"DarkMode_Explorer":L"Explorer",NULL); }
    COMBOBOXINFO ci={sizeof ci}; // scroll bar and edges of the filter list and the About text
    if(t&&GetComboBoxInfo(g_drop,&ci)) t(ci.hwndList,g_dark?L"DarkMode_Explorer":L"Explorer",NULL);
    if(t&&g_about) t(GetDlgItem(g_about,200),g_dark?L"DarkMode_Explorer":L"Explorer",NULL);
    for(HWND w:{g_win,g_prev,g_mini,g_about}) if(w) RedrawWindow(w,NULL,NULL,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN);
}
// chosen from the tray menu or the settings list
static void SetTheme(int mode){
    g_theme=mode; IniSet(L"Theme",std::to_wstring(mode));
    if(g_set) SendMessageW(g_cDark,CB_SETCURSEL,mode,0);
    ApplyTheme();
}
static void LoadConfig(){
    g_max=GetPrivateProfileIntW(L"Settings",L"Limit",1000,Ini().c_str());
    g_maximg=GetPrivateProfileIntW(L"Settings",L"ImageLimit",0,Ini().c_str());
    // older versions stored only a Dark on/off key
    g_theme=GetPrivateProfileIntW(L"Settings",L"Theme",GetPrivateProfileIntW(L"Settings",L"Dark",0,Ini().c_str())!=0,Ini().c_str());
    if(g_theme<0||g_theme>2) g_theme=0;
    g_stay=GetPrivateProfileIntW(L"Settings",L"KeepOpen",0,Ini().c_str())!=0;
    for(int i=0;i<3;i++){
        WORD v=(WORD)GetPrivateProfileIntW(L"Settings",KEYNAME[i],DEF_KEY[i],Ini().c_str());
        g_key[i]=(LOBYTE(v)&&(HIBYTE(v)&14))?v:DEF_KEY[i];
    }
    g_warn=GetPrivateProfileIntW(L"Settings",L"WarnDelete",0,Ini().c_str())!=0;
    g_kinds=GetPrivateProfileIntW(L"Settings",L"PasteKinds",PASTE_ALL,Ini().c_str())&PASTE_ALL;
    if(!g_kinds) g_kinds=PASTE_ALL;
    int d=GetPrivateProfileIntW(L"Settings",L"DeleteDays",0,Ini().c_str()),
        di=GetPrivateProfileIntW(L"Settings",L"DeleteImageDays",0,Ini().c_str());
    // settings from 2.1.9 have no on/off key: a number above 0 meant on
    g_daysOn=GetPrivateProfileIntW(L"Settings",L"DeleteOn",d>0,Ini().c_str())!=0&&d>0;
    g_imgdaysOn=GetPrivateProfileIntW(L"Settings",L"DeleteImageOn",di>0,Ini().c_str())!=0&&di>0;
    if(d>0) g_days=d; if(di>0) g_imgdays=di;
    wchar_t c[24]=L""; GetPrivateProfileStringW(L"Settings",L"LastCheck",L"0",c,24,Ini().c_str()); g_checked=_wcstoui64(c,NULL,10);
    g_rep=GetPrivateProfileIntW(L"Settings",L"ReplaceWinV",0,Ini().c_str())!=0;
    g_hours=GetPrivateProfileIntW(L"Settings",L"MiniHours",24,Ini().c_str());
    if(g_hours!=48&&g_hours!=72) g_hours=24;
    ApplyTheme();
}
// removes the given clips, group by group
static bool RemoveItems(const std::vector<Item>& t){
    bool ok=true;
    for(int g=0;g<G_COUNT;g++){
        std::vector<ULONGLONG> ids;
        for(auto& it:t) if(it.grp==g) ids.push_back(it.id);
        if(!Remove(g,ids)) ok=false;
    }
    return ok;
}
// clips older than the limits; Saved clips are never included
static std::vector<Item> Expired(int days,int imgdays){
    std::vector<Item> out; if(days<=0&&imgdays<=0) return out;
    const ULONGLONG DAY=864000000000ULL; ULONGLONG now=Now();
    Scan();
    for(auto& it:g_items){
        if(it.mark||it.time>now) continue;
        ULONGLONG age=(now-it.time)/DAY;
        if((days>0&&age>=(ULONGLONG)days)||(imgdays>0&&it.grp==G_IMAGE&&age>=(ULONGLONG)imgdays)) out.push_back(it);
    }
    return out;
}
static void AutoDelete(){
    g_checked=Now(); IniSet(L"LastCheck",std::to_wstring(g_checked));
    std::vector<Item> t=Expired(g_daysOn?g_days:0,g_imgdaysOn?g_imgdays:0); if(t.empty()) return;
    RemoveItems(t);
    if(IsWindowVisible(g_win)) Reload(); else Scan();
    if(IsWindowVisible(g_mini)) MiniReload();
}
// runs the check only when 12 hours have passed since the last one
static void AutoDeleteDue(){
    ULONGLONG now=Now();
    if((g_daysOn||g_imgdaysOn)&&(now<g_checked||now-g_checked>=12*HOUR)) AutoDelete();
}
// deletes the oldest non-bookmarked items beyond 'keep'
static void Trim(int keep,int slack=0,int only=-1){ // only: a single group
    Scan(); std::vector<ULONGLONG> ids[G_COUNT]; int n=0,extra=0; // newest first
    for(auto& it:g_items) if(!it.mark&&(only<0||it.grp==only)&&++n>keep){ ids[it.grp].push_back(it.id); extra++; }
    if(extra<slack) return;
    for(int g=0;g<G_COUNT;g++) Remove(g,ids[g]);
    if(extra) Scan();
}
static std::wstring Describe(WORD k){
    BYTE vk=LOBYTE(k),m=HIBYTE(k); std::wstring s;
    if(m&8) s+=L"Win + "; if(m&2) s+=L"Ctrl + "; if(m&4) s+=L"Alt + "; if(m&1) s+=L"Shift + ";
    if((vk>='A'&&vk<='Z')||(vk>='0'&&vk<='9')) return s+(wchar_t)vk;
    LONG l=MapVirtualKeyW(vk,0)<<16; if((vk>=VK_PRIOR&&vk<=VK_DELETE)||vk==VK_DIVIDE) l|=1<<24;
    wchar_t n[32]; if(GetKeyNameTextW(l,n,32)) return s+n;
    return s+L"Key "+std::to_wstring(vk);
}
static LRESULT CALLBACK BoxProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_SETFOCUS) g_cap=w;
    if(m==WM_KILLFOCUS||m==WM_NCDESTROY) g_cap=NULL;
    if(m==WM_APP+5){
        Key(0xE8,false); Key(0xE8,true); // stops Start menu / Alt menu
        int i=GetDlgCtrlID(w)-106;
        g_new[i]=wp==VK_BACK?DEF_KEY[i]:(WORD)wp;
        SetWindowTextW(w,Describe(g_new[i]).c_str()); return 0;
    }
    return CallWindowProcW(g_oldBox,w,m,wp,lp);
}
static bool RunsAtStart(){
    return RegGetValueW(HKEY_CURRENT_USER,RUN,L"Clipboard Manager",RRF_RT_REG_SZ,NULL,NULL,NULL)==ERROR_SUCCESS;
}
static bool Checked(HWND h){ return SendMessageW(h,BM_GETCHECK,0,0)==BST_CHECKED; }
static bool SaveConfig(){
    if(g_new[0]==g_new[1]||g_new[0]==g_new[2]||g_new[1]==g_new[2]){
        MessageBoxW(g_set,L"Each action needs a different shortcut.",L"Clipboard Manager",MB_OK); return false;
    }
    wchar_t d[16]; GetWindowTextW(g_eDays,d,16); int days=_wtoi(d);
    GetWindowTextW(g_eImgDays,d,16); int imgdays=_wtoi(d);
    bool on=Checked(g_cDays),imgon=Checked(g_cImgDays);
    if((on&&days<1)||(imgon&&imgdays<1)){
        MessageBoxW(g_set,L"Auto delete needs 1 day or more.",L"Clipboard Manager",MB_OK|MB_ICONINFORMATION); return false;
    }
    // warn when auto delete is switched on, or its limit made shorter
    if((on&&(!g_daysOn||days<g_days))||(imgon&&(!g_imgdaysOn||imgdays<g_imgdays))){
        size_t n=Expired(on?days:0,imgon?imgdays:0).size();
        std::wstring q=L"Auto delete also applies to the clips you have now. Old clips will be PERMANENTLY deleted automatically.\n\n"
            L"Clips to be deleted right now: "+std::to_wstring(n)+L"\n(Pinned clips are kept.)\n\n"
            L"If you need a backup, click No and use Export first.\n\nTurn on auto delete?";
        if(MessageBoxW(g_set,q.c_str(),L"Clipboard Manager",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return false;
    }
    bool changed=on!=g_daysOn||imgon!=g_imgdaysOn||days!=g_days||imgdays!=g_imgdays;
    g_daysOn=on; g_imgdaysOn=imgon; if(days>0) g_days=days; if(imgdays>0) g_imgdays=imgdays;
    IniSet(L"DeleteOn",on?L"1":L"0"); IniSet(L"DeleteImageOn",imgon?L"1":L"0");
    IniSet(L"DeleteDays",std::to_wstring(g_days)); IniSet(L"DeleteImageDays",std::to_wstring(g_imgdays));
    for(int i=0;i<3;i++){ g_key[i]=g_new[i]; IniSet(KEYNAME[i],std::to_wstring(g_new[i])); }
    g_auto=Checked(g_cPrev); g_theme=(int)SendMessageW(g_cDark,CB_GETCURSEL,0,0); g_stay=Checked(g_cStay); g_warn=Checked(g_cWarn);
    IniSet(L"WarnDelete",g_warn?L"1":L"0");
    g_kinds=g_newKinds; IniSet(L"PasteKinds",std::to_wstring(g_kinds));
    g_rep=Checked(g_cRep); g_hours=24*((int)SendMessageW(g_cHours,CB_GETCURSEL,0,0)+1);
    IniSet(L"ReplaceWinV",g_rep?L"1":L"0"); IniSet(L"MiniHours",std::to_wstring(g_hours));
    ShowWindow(g_mini,SW_HIDE);
    wchar_t b[16]; GetWindowTextW(g_eMax,b,16); g_max=_wtoi(b);
    GetWindowTextW(g_eImg,b,16); g_maximg=_wtoi(b); IniSet(L"ImageLimit",std::to_wstring(g_maximg));
    IniSet(L"Preview",g_auto?L"1":L"0"); IniSet(L"Theme",std::to_wstring(g_theme)); IniSet(L"KeepOpen",g_stay?L"1":L"0");
    IniSet(L"Limit",std::to_wstring(g_max));
    if(Checked(g_cRun)){
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(NULL,exe,MAX_PATH);
        std::wstring q=L"\""+std::wstring(exe)+L"\"";
        RegSetKeyValueW(HKEY_CURRENT_USER,RUN,L"Clipboard Manager",REG_SZ,q.c_str(),(DWORD)((q.size()+1)*2));
    } else RegDeleteKeyValueW(HKEY_CURRENT_USER,RUN,L"Clipboard Manager");
    ApplyTheme(); if(changed) AutoDelete(); if(g_max>0) Trim(g_max);
    if(g_maximg>0) Trim(g_maximg,0,G_IMAGE);
    if(IsWindowVisible(g_win)) Reload();
    if(!g_stay&&IsWindowVisible(g_win)) ShowWindow(g_win,SW_HIDE); // back to hide-on-click-outside
    return true;
}
static bool PickFile(bool save,wchar_t* path){
    OPENFILENAMEW o={}; o.lStructSize=sizeof o; o.hwndOwner=g_pick?g_pick:g_set; o.lpstrFile=path; o.nMaxFile=MAX_PATH;
    o.lpstrFilter=L"Clipboard backup (*.cmbak)\0*.cmbak\0"; o.lpstrDefExt=L"cmbak";
    o.Flags=OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    return save?GetSaveFileNameW(&o):GetOpenFileNameW(&o);
}
// backup: "CMB1", then per item: name[21] wchar, FILETIME, size, data
static bool W(HANDLE h,const void* p,DWORD n){ DWORD d=0; return WriteFile(h,p,n,&d,NULL)&&d==n; }
static bool R(HANDLE h,void* p,DWORD n){ DWORD d=0; return ReadFile(h,p,n,&d,NULL)&&d==n; }
static bool Export(const std::vector<Item>& list,const wchar_t* file){
    wchar_t path[MAX_PATH]; lstrcpynW(path,file,MAX_PATH); if(!PickFile(true,path)) return false;
    HANDLE h=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    bool ok=h!=INVALID_HANDLE_VALUE&&W(h,"CMB1",4); int count=0;
    for(auto& it:list){
        if(!ok) break;
        Bytes b; if(!ReadClip(it.grp,it.id,it.off,b,200u*1024*1024)) continue;
        DWORD n=(DWORD)b.size(); wchar_t name[22]={};
        wsprintfW(name,L"%08X%08X.clip",(DWORD)(it.id>>32),(DWORD)it.id);
        ok=W(h,name,42)&&W(h,&it.time,8)&&W(h,&n,4)&&W(h,b.data(),n); count++;
    }
    if(h!=INVALID_HANDLE_VALUE) CloseHandle(h);
    MessageBoxW(g_pick,ok?(L"Exported "+std::to_wstring(count)+L" items.").c_str():L"Export failed.",L"Clipboard Manager",MB_OK);
    return ok;
}
static void Import(){
    wchar_t path[MAX_PATH]=L""; if(!PickFile(false,path)) return;
    HANDLE h=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    char magic[4]; int count=0;
    if(h==INVALID_HANDLE_VALUE||!R(h,magic,4)||memcmp(magic,"CMB1",4)){
        if(h!=INVALID_HANDLE_VALUE) CloseHandle(h);
        MessageBoxW(g_set,L"Not a valid backup file.",L"Clipboard Manager",MB_OK); return;
    }
    wchar_t name[22]; FILETIME t; DWORD n;
    while(R(h,name,42)&&R(h,&t,8)&&R(h,&n,4)&&n<=200u*1024*1024){
        name[21]=0;
        // only our own file names, so a backup can't write elsewhere
        if(wcsspn(name,L"0123456789ABCDEF")!=16||wcscmp(name+16,L".clip")) break;
        Bytes b(n); if(!R(h,b.data(),n)||n<16||memcmp(b.data(),"CLP1",4)) break;
        ULONGLONG id=wcstoull(name,NULL,16),tm=((ULONGLONG)t.dwHighDateTime<<32)|t.dwLowDateTime;
        int g=GroupOf(((DWORD*)b.data())[1]);
        if(Exists(g,id)) continue; // already there
        if(!Append(g,id,tm,b)) break;
        count++;
    }
    CloseHandle(h);
    if(IsWindowVisible(g_win)) Reload();
    MessageBoxW(g_set,(L"Imported "+std::to_wstring(count)+L" new items.").c_str(),L"Clipboard Manager",MB_OK);
}
// Export / Delete window: choose which list to act on
static const int CATS=8;
static const wchar_t* CAT[CATS]={L"All",L"Pinned only",L"All (leave Pinned)",L"Text",L"Images",L"Files",L"Codes",L"Links"};
static const wchar_t* CATFILE[CATS]={L"clipboard-all",L"clipboard-pinned",L"clipboard-unpinned",L"clipboard-text",
    L"clipboard-images",L"clipboard-files",L"clipboard-codes",L"clipboard-links"};
static bool g_del=false; // the picker deletes (else exports)
static HWND g_combo,g_cLeave,g_count;
static std::vector<Item> Select(int cat,bool leave){
    std::vector<Item> out; Scan(); g_batch=true;
    for(auto& it:g_items){
        bool text=it.kind==K_TEXT||it.kind==K_RICH,ok=true;
        if(cat==1) ok=it.mark!=0;
        else if(cat==2) ok=!it.mark;
        else if(cat==3) ok=text;
        else if(cat==4) ok=it.kind==K_IMAGE;
        else if(cat==5) ok=it.kind==K_FILES;
        else if(cat>=6){ ok=text; if(ok){ LoadBody(it); ok=cat==6?IsCode(it.body):IsLink(it.body); } }
        if(cat>=3&&leave&&it.mark) ok=false;
        if(ok){ out.push_back(it); std::wstring().swap(out.back().body); out.back().loaded=false; }
    }
    EndBatch();
    return out;
}
static int Cat(){ return (int)SendMessageW(g_combo,CB_GETCURSEL,0,0); }
static void Count(){
    int c=Cat(); EnableWindow(g_cLeave,c>=3); // the first three already say what happens to Saved
    size_t n=Select(c,Checked(g_cLeave)).size();
    SetWindowTextW(g_count,(std::to_wstring(n)+(n==1?L" clip selected":L" clips selected")).c_str());
    EnableWindow(GetDlgItem(g_pick,IDOK),n!=0);
}
static bool RunPick(){
    int c=Cat(); std::vector<Item> t=Select(c,Checked(g_cLeave)); if(t.empty()) return false;
    if(!g_del) return Export(t,CATFILE[c]);
    std::wstring q=L"Delete "+std::to_wstring(t.size())+L" clip(s) from \""+CAT[c]+L"\"?\n\nThey will be PERMANENTLY deleted and cannot be recovered."
        L"\nIf you need a backup, click No and use Export first.";
    if(c==0) q+=L"\nClips kept on top are deleted too.";
    if(MessageBoxW(g_pick,q.c_str(),L"Clipboard Manager",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES) return false;
    bool ok=true;
    if(c==0) for(int g=0;g<=G_PIN;g++){ DeleteFileW(GPath(g).c_str()); DeleteFileW((GPath(g)+L".tmp").c_str()); g_dirty=true; }
    else ok=RemoveItems(t);
    if(IsWindowVisible(g_win)) Reload();
    if(!ok) MessageBoxW(g_pick,L"Could not delete all of the clips.",L"Clipboard Manager",MB_OK);
    return true;
}
static void ClosePick(){
    HWND w=g_pick; g_pick=NULL; EnableWindow(g_set,TRUE); SetForegroundWindow(g_set); DestroyWindow(w);
}
static LRESULT CALLBACK PickProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_COMMAND){
        if(LOWORD(wp)==IDOK){ if(RunPick()) ClosePick(); else Count(); }
        else if(LOWORD(wp)==IDCANCEL) ClosePick();
        else if((LOWORD(wp)==301&&HIWORD(wp)==CBN_SELCHANGE)||LOWORD(wp)==302) Count();
        return 0;
    }
    if(m==WM_CLOSE){ ClosePick(); return 0; }
    return DefWindowProcW(w,m,wp,lp);
}
static HWND PCtl(const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int cx,int cy,int id){
    HWND h=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,cx,cy,g_pick,(HMENU)(INT_PTR)id,GetModuleHandleW(NULL),NULL);
    SendMessageW(h,WM_SETFONT,(WPARAM)g_font,0); return h;
}
static void ShowPick(bool del){
    if(g_pick) return;
    g_del=del;
    WNDCLASSW wc={}; wc.lpfnWndProc=PickProc; wc.hInstance=GetModuleHandleW(NULL); wc.lpszClassName=L"ClipboardManagerPick";
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
    RECT r={0,0,300,154},s; DWORD st=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU; AdjustWindowRect(&r,st,FALSE);
    GetWindowRect(g_set,&s);
    g_pick=CreateWindowW(wc.lpszClassName,del?L"Delete / Remove":L"Export",st,s.left+30,s.top+200,r.right-r.left,r.bottom-r.top,g_set,NULL,wc.hInstance,NULL);
    g_combo=PCtl(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,16,16,268,240,301);
    for(int i=0;i<CATS;i++){
        std::wstring t=std::wstring(del?L"Delete ":L"Export ")+CAT[i];
        SendMessageW(g_combo,CB_ADDSTRING,0,(LPARAM)t.c_str());
    }
    SendMessageW(g_combo,CB_SETCURSEL,0,0);
    g_cLeave=PCtl(L"BUTTON",L"Leave Pinned clips",BS_AUTOCHECKBOX|WS_TABSTOP,16,50,268,22,302);
    SendMessageW(g_cLeave,BM_SETCHECK,del,0); // deleting keeps Saved unless unticked
    g_count=PCtl(L"STATIC",L"",0,16,82,268,20,0);
    PCtl(L"BUTTON",del?L"Delete":L"Export...",BS_DEFPUSHBUTTON|WS_TABSTOP,104,112,86,28,IDOK);
    PCtl(L"BUTTON",L"Cancel",WS_TABSTOP,198,112,86,28,IDCANCEL);
    Count(); EnableWindow(g_set,FALSE); ShowWindow(g_pick,SW_SHOW); SetFocus(g_combo);
}
// Option window: check boxes for what Quick paste older / newer goes through
static const wchar_t* KINDNAME[PASTE_KINDS+1]={L"All",L"Text",L"Image",L"Files",L"Code",L"Link"};
static int KindMask(){ // boxes 401..405 follow "All" (400)
    int m=0; for(int i=0;i<PASTE_KINDS;i++) if(Checked(GetDlgItem(g_pick,401+i))) m|=1<<i;
    return m;
}
static LRESULT CALLBACK KindProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_COMMAND){
        int id=LOWORD(wp);
        if(id==IDOK){ int k=KindMask(); if(k){ g_newKinds=k; ClosePick(); } }
        else if(id==IDCANCEL) ClosePick();
        else if(id>=400&&id<=400+PASTE_KINDS){
            if(id==400) for(int i=0;i<PASTE_KINDS;i++) SendMessageW(GetDlgItem(w,401+i),BM_SETCHECK,Checked(GetDlgItem(w,400)),0);
            else SendMessageW(GetDlgItem(w,400),BM_SETCHECK,KindMask()==PASTE_ALL,0);
            EnableWindow(GetDlgItem(w,IDOK),KindMask()!=0); // at least one is needed
        }
        return 0;
    }
    if(m==WM_CLOSE){ ClosePick(); return 0; }
    return DefWindowProcW(w,m,wp,lp);
}
static void ShowKinds(){
    if(g_pick) return;
    WNDCLASSW wc={}; wc.lpfnWndProc=KindProc; wc.hInstance=GetModuleHandleW(NULL); wc.lpszClassName=L"ClipboardManagerKinds";
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
    RECT r={0,0,220,138},s; DWORD st=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU; AdjustWindowRect(&r,st,FALSE);
    GetWindowRect(g_set,&s);
    g_pick=CreateWindowW(wc.lpszClassName,L"Quick paste list",st,s.left+80,s.top+120,r.right-r.left,r.bottom-r.top,g_set,NULL,wc.hInstance,NULL);
    for(int i=0;i<=PASTE_KINDS;i++){
        HWND b=PCtl(L"BUTTON",KINDNAME[i],BS_AUTOCHECKBOX|WS_TABSTOP,24+i/3*104,14+i%3*25,80,22,400+i); // two columns of three
        SendMessageW(b,BM_SETCHECK,i?(g_newKinds>>(i-1))&1:g_newKinds==PASTE_ALL,0);
    }
    PCtl(L"BUTTON",L"OK",BS_DEFPUSHBUTTON|WS_TABSTOP,24,98,86,28,IDOK);
    PCtl(L"BUTTON",L"Cancel",WS_TABSTOP,118,98,86,28,IDCANCEL);
    EnableWindow(g_set,FALSE); ShowWindow(g_pick,SW_SHOW); SetFocus(GetDlgItem(g_pick,400));
}
static LRESULT CALLBACK SetProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_COMMAND){
        if(LOWORD(wp)==IDOK){ if(SaveConfig()) DestroyWindow(w); }
        else if(LOWORD(wp)==IDCANCEL) DestroyWindow(w);
        else if(LOWORD(wp)==114) EnableWindow(g_eDays,Checked(g_cDays));
        else if(LOWORD(wp)==115) EnableWindow(g_eImgDays,Checked(g_cImgDays));
        else if(LOWORD(wp)==201) ShowPick(true);
        else if(LOWORD(wp)==202) ShowPick(false);
        else if(LOWORD(wp)==203) Import();
        else if(LOWORD(wp)==204) ShowKinds();
        return 0;
    }
    if(m==WM_CTLCOLORSTATIC&&((HWND)lp==g_box[0]||(HWND)lp==g_box[1]||(HWND)lp==g_box[2])){ // white, like the other fields
        SetBkColor((HDC)wp,GetSysColor(COLOR_WINDOW)); return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    if(m==WM_DESTROY){ g_set=NULL; return 0; }
    return DefWindowProcW(w,m,wp,lp);
}
static HWND Ctl(const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int cx,int cy,int id){
    HWND h=CreateWindowExW(wcscmp(cls,L"EDIT")?0:WS_EX_CLIENTEDGE,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,cx,cy,g_set,(HMENU)(INT_PTR)id,GetModuleHandleW(NULL),NULL);
    SendMessageW(h,WM_SETFONT,(WPARAM)g_font,0); return h;
}
static void ShowSettings(){
    if(g_set){ SetForegroundWindow(g_set); return; }
    WNDCLASSW wc={}; wc.lpfnWndProc=SetProc; wc.hInstance=GetModuleHandleW(NULL); wc.lpszClassName=L"ClipboardManagerSettings";
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    wc.hIcon=LoadIconW(wc.hInstance,MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
    RECT r={0,0,370,448}; DWORD st=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU; AdjustWindowRect(&r,st,FALSE);
    g_set=CreateWindowW(wc.lpszClassName,L"Clipboard Manager - Settings",st,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,NULL,NULL,wc.hInstance,NULL);
    DWORD cb=BS_AUTOCHECKBOX|WS_TABSTOP;
    // one column: labels on the left, fields on the right, then check boxes and buttons
    g_cPrev=Ctl(L"BUTTON",L"Show preview",cb,18,14,150,22,101);
    Ctl(L"STATIC",L"Theme:",0,180,17,50,20,0);
    g_cDark=Ctl(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,236,13,116,120,103);
    for(const wchar_t* n:{L"Light",L"Dark",L"System"}) SendMessageW(g_cDark,CB_ADDSTRING,0,(LPARAM)n);
    SendMessageW(g_cDark,CB_SETCURSEL,g_theme,0);
    Ctl(L"STATIC",L"History limit (0 = no limit)",0,18,50,160,20,0);
    g_eMax=Ctl(L"EDIT",std::to_wstring(g_max).c_str(),ES_NUMBER|WS_TABSTOP,180,47,172,24,104);
    SendMessageW(g_eMax,EM_SETLIMITTEXT,6,0);
    Ctl(L"STATIC",L"Image limit (0 = no extra)",0,18,81,160,20,0);
    g_eImg=Ctl(L"EDIT",std::to_wstring(g_maximg).c_str(),ES_NUMBER|WS_TABSTOP,180,78,172,24,111);
    SendMessageW(g_eImg,EM_SETLIMITTEXT,6,0);
    const wchar_t* lab[3]={L"Open clipboard",L"Quick paste older",L"Quick paste newer"};
    for(int i=0;i<3;i++){
        Ctl(L"STATIC",lab[i],0,18,112+i*31,160,20,0);
        g_new[i]=g_key[i];
        g_box[i]=Ctl(L"EDIT",Describe(g_new[i]).c_str(),ES_READONLY|WS_TABSTOP,180,109+i*31,172,24,106+i);
        g_oldBox=(WNDPROC)SetWindowLongPtrW(g_box[i],GWLP_WNDPROC,(LONG_PTR)BoxProc);
    }
    Ctl(L"STATIC",L"Quick paste list",0,18,206,160,20,0);
    g_newKinds=g_kinds;
    Ctl(L"BUTTON",L"Option",WS_TABSTOP,179,201,174,28,204);
    g_cRun=Ctl(L"BUTTON",L"Start with Windows",cb,18,237,155,22,102);
    g_cWarn=Ctl(L"BUTTON",L"Warn before deleting a clip",cb,180,237,172,22,110);
    g_cStay=Ctl(L"BUTTON",L"Keep window open until closed or pasted",cb,18,261,334,22,105);
    g_cRep=Ctl(L"BUTTON",L"Replace Windows default clipboard",cb,18,285,216,22,116);
    Ctl(L"STATIC",L"of",0,238,288,14,20,0);
    g_cHours=Ctl(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,256,284,52,120,117);
    for(const wchar_t* h:{L"24",L"48",L"72"}) SendMessageW(g_cHours,CB_ADDSTRING,0,(LPARAM)h);
    SendMessageW(g_cHours,CB_SETCURSEL,g_hours/24-1,0);
    Ctl(L"STATIC",L"hours",0,314,288,44,20,0);
    g_cDays=Ctl(L"BUTTON",L"Auto delete clips (all) after",cb,18,309,206,22,114);
    g_eDays=Ctl(L"EDIT",std::to_wstring(g_days).c_str(),ES_NUMBER|WS_TABSTOP,236,308,72,24,112);
    Ctl(L"STATIC",L"days",0,314,312,44,20,0);
    g_cImgDays=Ctl(L"BUTTON",L"Auto delete images after",cb,18,337,206,22,115);
    g_eImgDays=Ctl(L"EDIT",std::to_wstring(g_imgdays).c_str(),ES_NUMBER|WS_TABSTOP,236,336,72,24,113);
    Ctl(L"STATIC",L"days",0,314,340,44,20,0);
    SendMessageW(g_eDays,EM_SETLIMITTEXT,4,0); SendMessageW(g_eImgDays,EM_SETLIMITTEXT,4,0);
    Ctl(L"BUTTON",L"Import...",WS_TABSTOP,17,370,108,30,203);
    Ctl(L"BUTTON",L"Export...",WS_TABSTOP,131,370,108,30,202);
    Ctl(L"BUTTON",L"Delete...",WS_TABSTOP,245,370,108,30,201);
    Ctl(L"BUTTON",L"Save",BS_DEFPUSHBUTTON|WS_TABSTOP,131,406,108,30,IDOK);
    Ctl(L"BUTTON",L"Cancel",WS_TABSTOP,245,406,108,30,IDCANCEL);
    SendMessageW(g_cPrev,BM_SETCHECK,g_auto,0); SendMessageW(g_cStay,BM_SETCHECK,g_stay,0);
    SendMessageW(g_cWarn,BM_SETCHECK,g_warn,0); SendMessageW(g_cRep,BM_SETCHECK,g_rep,0);
    SendMessageW(g_cDays,BM_SETCHECK,g_daysOn,0); SendMessageW(g_cImgDays,BM_SETCHECK,g_imgdaysOn,0);
    EnableWindow(g_eDays,g_daysOn); EnableWindow(g_eImgDays,g_imgdaysOn);
    SendMessageW(g_cRun,BM_SETCHECK,RunsAtStart(),0);
    ShowWindow(g_set,SW_SHOW); SetForegroundWindow(g_set);
}
