// Stage 2: history window, Win+V, paste / copy / delete
struct Item { int grp; ULONGLONG id,off; std::wstring title; DWORD kind; ULONGLONG time; DWORD mark; std::wstring body; bool loaded; };
typedef std::vector<std::pair<UINT,Bytes>> Formats;
static std::vector<Item> g_items;
static HWND g_mini=NULL; // simple Win+V window (mini.h)
static bool g_rep=false; // setting: replace the Windows clipboard on Win+V
static std::vector<std::pair<std::pair<int,ULONGLONG>,Gdiplus::Bitmap*>> g_thumbs;
static HWND g_win,g_list,g_main,g_target;
static HFONT g_font,g_sfont;
static HWND g_saved; // status bar, right side
static WNDPROC g_oldList;
static DWORD g_skipSeq=0;
static Formats g_backup;
static bool g_restore=false;
static std::vector<int> g_view;
static HWND g_edit,g_drop,g_about;
static WNDPROC g_oldEdit,g_oldDrop,g_oldDropList;
static int g_filter=0;
static const wchar_t* FILTERS[7]={L"All",L"Text",L"Image",L"Files",L"Code",L"Link",L"Pinned"};
static HWND g_prev,g_pedit,g_status;
static std::wstring g_ptext; // preview text, re-set when the scrollbar appears
static SIZE g_psize;         // preview size when a drag starts
static Gdiplus::Bitmap* g_img=NULL;
static IStream* g_stm=NULL;
static WNDPROC g_oldP;
static bool g_nav=false,g_eat=false,g_auto=true,g_peek=false; // g_peek: Space held, preview off
static HWND g_tip;
static bool g_xhot=false,g_xdown=false; // preview close button
static const int TH=26,XW=32;           // preview title bar height, close button width
static bool g_bare=false;                // temporary preview (Space peek, Quick paste): no title bar
static int BarH(){ return g_bare?5:TH; } // the thin strip left on top still resizes
static RECT CloseRect(HWND w){ RECT r; GetClientRect(w,&r); RECT x={r.right-XW,0,r.right,TH}; if(g_bare) SetRectEmpty(&x); return x; }
static void QueuePreview();
static volatile bool g_surf=false;
// shortcuts: low byte = key, high byte = 1 Shift, 2 Ctrl, 4 Alt, 8 Win
static const WORD DEF_KEY[3]={MAKEWORD('V',8),MAKEWORD(VK_UP,3),MAKEWORD(VK_DOWN,3)}; // open, older, newer
static volatile WORD g_key[3]={DEF_KEY[0],DEF_KEY[1],DEF_KEY[2]};
static volatile HWND g_cap=NULL; // settings box waiting for a shortcut
static bool g_dark=false;
static bool g_warn=false;    // setting: ask before deleting a clip
static bool g_confirm=false; // that question is on screen: windows must not auto-hide
static bool g_stay=false; // setting: keep the window open until closed or pasted (otherwise it hides when focus is lost)
// remember the last outside window the user worked in, so Paste goes there while the window stays open
static void Track(HWND fg){
    if(!fg||fg==g_win||fg==g_prev) return;
    DWORD pid=0; GetWindowThreadProcessId(fg,&pid); if(pid==GetCurrentProcessId()) return;
    wchar_t c[32]=L""; GetClassNameW(fg,c,32);
    if(!wcscmp(c,L"Shell_TrayWnd")||!wcscmp(c,L"Shell_SecondaryTrayWnd")) return;
    g_target=fg;
}
static HBRUSH g_brush=NULL;
static COLORREF BG(){ return g_dark?RGB(32,32,32):GetSysColor(COLOR_WINDOW); }
static COLORREF FG(){ return g_dark?RGB(235,235,235):GetSysColor(COLOR_WINDOWTEXT); }
static LRESULT Colors(WPARAM dc){ SetTextColor((HDC)dc,FG()); SetBkColor((HDC)dc,BG()); return (LRESULT)g_brush; }
#include "kind.h"
// plain line icon (16x16) for each category: text, image, files, rich text, link, code
static void KindIcon(HDC dc,int x,int y,DWORD kind,bool sel){
    static const COLORREF light[]={0,RGB(90,98,110),RGB(126,58,160),RGB(150,105,20),RGB(37,99,200),RGB(13,128,128),RGB(40,130,60)};
    static const COLORREF dark[]={0,RGB(175,184,196),RGB(200,150,235),RGB(230,185,90),RGB(125,175,255),RGB(90,205,205),RGB(130,215,140)};
    DWORD k=kind<7?kind:0; if(!k) return;
    COLORREF c=sel?GetSysColor(COLOR_HIGHLIGHTTEXT):g_dark?dark[k]:light[k];
    HPEN pen=CreatePen(PS_SOLID,1,c); HGDIOBJ op=SelectObject(dc,pen),ob=SelectObject(dc,GetStockObject(NULL_BRUSH));
    auto line=[&](std::initializer_list<POINT> l){
        std::vector<POINT> p; for(POINT q:l) p.push_back({x+q.x,y+q.y});
        Polyline(dc,p.data(),(int)p.size());
    };
    if(k==K_TEXT){ line({{1,3},{15,3}}); line({{1,7},{15,7}}); line({{1,11},{10,11}}); }
    else if(k==K_IMAGE){
        RoundRect(dc,x+1,y+1,x+15,y+15,4,4);
        Ellipse(dc,x+9,y+4,x+12,y+7);
        line({{2,13},{6,8},{9,11},{10,10},{14,14}});
    }
    else if(k==I_LINK){ // globe
        Ellipse(dc,x+1,y+1,x+16,y+16); Ellipse(dc,x+5,y+1,x+12,y+16);
        line({{2,8},{15,8}});
    }
    else if(k==I_CODE){ // terminal window with >_
        RoundRect(dc,x,y+1,x+16,y+15,4,4);
        line({{3,5},{6,8},{3,11},{2,12}}); line({{8,11},{13,11}});
    }
    else if(k==K_FILES) line({{1,3},{6,3},{8,5},{15,5},{15,13},{1,13},{1,3}});
    else { line({{5,4},{1,8},{5,12},{6,13}}); line({{11,4},{15,8},{11,12},{10,13}}); line({{9,3},{6,14}}); }
    SelectObject(dc,op); SelectObject(dc,ob); DeleteObject(pen);
}

static bool ReadAll(const std::wstring& p,Bytes& b,DWORD limit){
    HANDLE h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE) return false;
    DWORD n=GetFileSize(h,NULL),got=0; if(n>limit) n=limit;
    b.resize(n); bool ok=ReadFile(h,b.data(),n,&got,NULL)&&got==n; CloseHandle(h); return ok;
}
static void LoadBody(Item& it){
    if(it.loaded) return; it.loaded=true; Bytes f;
    if(!ReadClip(it.grp,it.id,it.off,f,256*1024)||f.size()<16) return;
    size_t pos=16+(size_t)((DWORD*)f.data())[3]*2;
    if(pos+8>f.size()) return;
    DWORD tag,n; memcpy(&tag,&f[pos],4); memcpy(&n,&f[pos+4],4); pos+=8;
    size_t len=std::min<size_t>(n,f.size()-pos);
    if(tag==P_FILES){
        if(len<20) return; DWORD off; memcpy(&off,&f[pos],4); if(off>=len) return;
        pos+=off; len-=off;
    } else if(tag!=P_TEXT) return;
    it.body.assign((const wchar_t*)(f.data()+pos),len/2);
    for(auto& c:it.body) if(!c) c=L' ';
}
static bool IsLink(const std::wstring& t){
    size_t a=t.find_first_not_of(L" \r\n\t"); if(a==std::wstring::npos) return false;
    std::wstring x=t.substr(a,t.find_last_not_of(L" \r\n\t")-a+1);
    if(x.find_first_of(L" \r\n\t")!=std::wstring::npos) return false;
    return !StrCmpNIW(x.c_str(),L"http://",7)||!StrCmpNIW(x.c_str(),L"https://",8)||!StrCmpNIW(x.c_str(),L"www.",4);
}
static bool IsCode(const std::wstring& t){
    for(const wchar_t* k:{L"#include",L"<?php",L"</",L"function ",L"def ",L"class ",L"SELECT "})
        if(t.find(k)!=std::wstring::npos) return true;
    int lines=0,code=0; wchar_t last=0;
    for(size_t i=0;i<=t.size();i++){
        wchar_t c=i<t.size()?t[i]:L'\n';
        if(c==L'\n'){ if(last){ lines++; if(last==L';'||last==L'{'||last==L'}') code++; } last=0; }
        else if(c>32) last=c;
    }
    return code&&code*3>=lines;
}
// multi-selection, kept in the order the clips were picked (that is the paste order)
typedef std::pair<int,ULONGLONG> Key2; // group, id
static std::vector<Key2> g_marks;
static bool g_picked=false; // the highlighted row was chosen by the user, so Ctrl+click includes it
static int Order(const Item& it){ // 1-based pick number, 0 = not selected
    for(size_t i=0;i<g_marks.size();i++) if(g_marks[i].first==it.grp&&g_marks[i].second==it.id) return (int)i+1;
    return 0;
}
// filters: 0 All, 1 Text, 2 Image, 3 Files, 4 Code, 5 Link, 6 Bookmarks
static void Apply(int sel){
    wchar_t q[200]=L""; GetWindowTextW(g_edit,q,200);
    g_view.clear(); g_batch=true; // searching may read every clip
    for(int i=0;i<(int)g_items.size();i++){
        Item& it=g_items[i]; bool text=it.kind==K_TEXT||it.kind==K_RICH, ok=true;
        if(g_filter==1) ok=text;
        else if(g_filter==2) ok=it.kind==K_IMAGE;
        else if(g_filter==3) ok=it.kind==K_FILES;
        else if(g_filter==4||g_filter==5){ ok=text; if(ok){ LoadBody(it); ok=g_filter==4?IsCode(it.body):IsLink(it.body); } }
        else if(g_filter==6) ok=it.mark!=0;
        if(ok&&q[0]&&!StrStrIW(it.title.c_str(),q)){ LoadBody(it); ok=StrStrIW(it.body.c_str(),q)!=NULL; }
        if(ok) g_view.push_back(i);
    }
    EndBatch();
    std::vector<Key2> keep; // a clip that is no longer listed must not stay selected
    for(auto& k:g_marks) for(int i:g_view) if(g_items[i].grp==k.first&&g_items[i].id==k.second){ keep.push_back(k); break; }
    g_marks.swap(keep); g_picked=false;
    int n=(int)g_view.size(); if(sel>=n) sel=n-1; if(sel<0) sel=0;
    SendMessageW(g_list,LB_SETCOUNT,n,0); SendMessageW(g_list,LB_SETCURSEL,sel,0);
    InvalidateRect(g_list,NULL,TRUE); QueuePreview();
}
// " W x H" of a stored image, read from the PNG header without loading the picture
static std::wstring ImageSize(HANDLE h,ULONGLONG blob,DWORD size,size_t pos){
    DWORD part[2]; // tag, length
    for(;pos+8<=size&&RdAt(h,blob+pos,part,8);pos+=8+(size_t)part[1]){
        if(part[0]!=P_PNG) continue;
        BYTE p[24]; if(part[1]<24||!RdAt(h,blob+pos+8,p,24)) break;
        auto be=[&p](int i){ return (DWORD)p[i]<<24|(DWORD)p[i+1]<<16|(DWORD)p[i+2]<<8|p[i+3]; };
        return L" "+std::to_wstring(be(16))+L" x "+std::to_wstring(be(20));
    }
    return L"";
}
static void Scan(){
    // nothing written since last time (by us or anyone else): keep the list, read nothing
    static ULONGLONG seen[G_COUNT][2];
    for(int g=0;g<G_COUNT;g++){
        WIN32_FILE_ATTRIBUTE_DATA a={}; GetFileAttributesExW(GPath(g).c_str(),GetFileExInfoStandard,&a);
        ULONGLONG size=((ULONGLONG)a.nFileSizeHigh<<32)|a.nFileSizeLow;
        ULONGLONG time=((ULONGLONG)a.ftLastWriteTime.dwHighDateTime<<32)|a.ftLastWriteTime.dwLowDateTime;
        if(size!=seen[g][0]||time!=seen[g][1]){ seen[g][0]=size; seen[g][1]=time; g_dirty=true; }
    }
    if(!g_dirty) return;
    g_dirty=false;
    std::vector<Item> old; old.swap(g_items); g_items.reserve(old.size()+1);
    auto key=[](const Item&a,const Item&b){ return a.grp!=b.grp?a.grp<b.grp:a.id<b.id; };
    std::sort(old.begin(),old.end(),key);
    for(int g=0;g<G_COUNT;g++){
        HANDLE h=GOpen(g,false); if(h==INVALID_HANDLE_VALUE) continue;
        ULONGLONG off=0,end=Len(h); Rec r;
        for(;Next(h,off,end,r);off+=sizeof r+r.size){
            Bytes b(std::min<DWORD>(r.size,1024));
            if(b.size()<16||!RdAt(h,off+sizeof r,b.data(),(DWORD)b.size())||memcmp(b.data(),"CLP1",4)) continue;
            DWORD* d=(DWORD*)b.data(); size_t n=d[3]; if(16+n*2>b.size()) continue;
            Item it; it.grp=g; it.id=r.id; it.off=off; it.time=r.time;
            it.kind=d[1]; it.mark=d[2]&1; it.loaded=false; it.title.assign((wchar_t*)(b.data()+16),n);
            if(it.kind==K_IMAGE) it.title+=ImageSize(h,off+sizeof r,r.size,16+n*2);
            auto o=std::lower_bound(old.begin(),old.end(),it,key); // keep cached search text
            if(o!=old.end()&&o->grp==g&&o->id==it.id&&o->loaded){ it.body=std::move(o->body); it.loaded=true; }
            g_items.push_back(it);
        }
        CloseHandle(h);
    }
    std::sort(g_items.begin(),g_items.end(),[](const Item&a,const Item&b){return a.time>b.time;});
}
static void Reload(){ Scan(); Apply(0); }
static void GdiDone(){ if(g_gdi&&!g_img&&g_thumbs.empty()){ Gdiplus::GdiplusShutdown(g_gdi); g_gdi=0; } }
static bool DibFromPng(const Bytes& png,Bytes& out){
    IStream* s=SHCreateMemStream(png.data(),(UINT)png.size()); if(!s) return false;
    bool ok=false; Gdi();
    {
        Gdiplus::Bitmap img(s); Gdiplus::BitmapData d;
        Gdiplus::Rect r(0,0,img.GetWidth(),img.GetHeight());
        if(img.GetLastStatus()==Gdiplus::Ok&&img.LockBits(&r,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&d)==Gdiplus::Ok){
            size_t row=(size_t)r.Width*4;
            BITMAPINFOHEADER bi={40,r.Width,r.Height,1,32,BI_RGB,(DWORD)(row*r.Height),0,0,0,0};
            out.assign((BYTE*)&bi,(BYTE*)&bi+40); out.resize(40+row*r.Height);
            for(int y=0;y<r.Height;y++) memcpy(&out[40+row*(r.Height-1-y)],(BYTE*)d.Scan0+(ptrdiff_t)d.Stride*y,row);
            img.UnlockBits(&d); ok=true;
        }
    }
    s->Release(); return ok;
}
static bool SetClip(const Formats& list){
    if(list.empty()||!OpenClipboard(g_main)) return false;
    EmptyClipboard();
    for(auto& f:list){
        HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE,f.second.size()); if(!h) continue;
        void* p=GlobalLock(h); memcpy(p,f.second.data(),f.second.size()); GlobalUnlock(h);
        if(!SetClipboardData(f.first,h)) GlobalFree(h);
    }
    CloseClipboard(); g_skipSeq=GetClipboardSequenceNumber(); return true;
}
static Formats LoadItem(const Item& it,bool plain){
    Formats out; Bytes f; if(!ReadClip(it.grp,it.id,it.off,f,200u*1024*1024)||f.size()<16) return out;
    size_t pos=16+(size_t)((DWORD*)f.data())[3]*2;
    while(pos+8<=f.size()){
        DWORD tag,n; memcpy(&tag,&f[pos],4); memcpy(&n,&f[pos+4],4); pos+=8;
        if(n>f.size()-pos) break;
        Bytes d(f.begin()+pos,f.begin()+pos+n); pos+=n;
        if(tag==P_TEXT){ d.resize(d.size()+2,0); out.push_back({CF_UNICODETEXT,d}); }
        else if(plain) continue;
        else if(tag==P_HTML){ d.push_back(0); out.push_back({fHtml,d}); }
        else if(tag==P_RTF){ d.push_back(0); out.push_back({fRtf,d}); }
        else if(tag==P_FILES) out.push_back({CF_HDROP,d});
        else if(tag==P_PNG){ Bytes dib; if(DibFromPng(d,dib)) out.push_back({CF_DIB,dib}); out.push_back({fPng,d}); }
    }
    return out;
}
// selected clips that cannot be joined (images) are pasted one after another, in pick order
struct Step { Item it; Formats data; bool plain; }; // data is empty: load the clip when its turn comes
static std::vector<Step> g_queue; // clips still waiting
static bool g_multi=false;        // a one-by-one paste is running
static DWORD g_qpid=0;            // program receiving it
static int g_retry=0;
static const size_t MAX_ONE_BY_ONE=20; // most clips pasted in one go
static void StopQueue(){ g_queue.clear(); g_multi=false; g_qpid=0; g_retry=0; KillTimer(g_main,5); }
// puts data on the clipboard, hides the window and (optionally) pastes
static bool Send(const Formats& data,bool paste){
    if(data.empty()) return false;
    StopQueue(); KillTimer(g_main,2); // a new action replaces an unfinished one
    if(paste&&!g_restore&&OpenClipboard(g_main)){
        g_backup.clear();
        UINT want[]={CF_UNICODETEXT,fHtml,fRtf,CF_HDROP,CF_DIB,fPng};
        for(UINT u:want){ Bytes b=Get(u); if(!b.empty()) g_backup.push_back({u,b}); }
        CloseClipboard();
    }
    if(!SetClip(data)) return false;
    ShowWindow(g_win,SW_HIDE); SetForegroundWindow(g_target); ShowWindow(g_mini,SW_HIDE);
    if(paste){ g_restore=true; KillTimer(g_main,3); SetTimer(g_main,2,100,NULL); }
    else g_restore=false;
    return true;
}
static void Act(int v,bool paste,bool plain){
    if(v<0||v>=(int)g_view.size()) return;
    Item it=g_items[g_view[v]]; // copy: Send can let a new clip shift the list
    if(Send(LoadItem(it,plain),paste)&&!paste) Touch(it.grp,it.id);
}
// the selected clips in pick order, or just row v when nothing is selected
static std::vector<Item> Targets(int v){
    std::vector<Item> out;
    for(auto& k:g_marks) for(auto& it:g_items) if(it.grp==k.first&&it.id==k.second){ out.push_back(it); break; }
    if(out.empty()&&v>=0&&v<(int)g_view.size()) out.push_back(g_items[g_view[v]]);
    return out;
}
// one clip as plain text: copied files become their paths, images give nothing
static std::wstring AsLines(const Item& it){
    std::wstring t;
    for(auto& f:LoadItem(it,it.kind!=K_FILES)){
        const Bytes& d=f.second;
        if(f.first==CF_UNICODETEXT) t=(const wchar_t*)d.data();
        else if(f.first==CF_HDROP&&d.size()>=20){
            DWORD off; memcpy(&off,d.data(),4); if(off>=d.size()) continue;
            const wchar_t* p=(const wchar_t*)(d.data()+off); size_t len=(d.size()-off)/2,i=0;
            t.clear();
            while(i<len&&p[i]){ size_t l=wcsnlen(p+i,len-i); if(!t.empty()) t+=L"\r\n"; t.append(p+i,l); i+=l+1; }
        }
    }
    while(!t.empty()&&(t.back()==L'\r'||t.back()==L'\n')) t.pop_back(); // no blank lines between clips
    return t;
}
static Formats StepData(const Step& s){
    if(!s.data.empty()) return s.data;
    bool text=s.it.kind==K_TEXT||s.it.kind==K_RICH; // plain would drop files and images
    return LoadItem(s.it,s.plain&&text);
}
static Formats TextData(const std::wstring& s){
    const BYTE* p=(const BYTE*)s.c_str();
    Formats data; data.push_back({CF_UNICODETEXT,Bytes(p,p+(s.size()+1)*2)}); return data;
}
// images and files get a paste of their own; neighbouring texts stay together, one per line
static void PasteInOrder(const std::vector<Item>& t,bool plain){
    std::vector<Step> q;
    for(size_t i=0;i<t.size();){
        std::wstring run; size_t j=i;
        for(;j<t.size()&&(t[j].kind==K_TEXT||t[j].kind==K_RICH);j++){
            if(j>i) run+=L"\r\n";
            run+=AsLines(t[j]);
        }
        if(j-i>1){ q.push_back({t[i],TextData(run),plain}); i=j; }
        else q.push_back({t[i++],Formats(),plain});
    }
    Formats first;
    while(!q.empty()&&(first=StepData(q[0])).empty()) q.erase(q.begin());
    if(!Send(first,true)) return;
    q.erase(q.begin()); g_queue.swap(q); g_multi=true;
}
// Enter / Ctrl+C: several selected texts are joined, one per line
static void Use(int v,bool paste,bool plain){
    std::vector<Item> t=Targets(v); if(t.empty()||g_confirm) return;
    if(t.size()==1){
        if(Send(LoadItem(t[0],plain),paste)&&!paste) Touch(t[0].grp,t[0].id);
        return;
    }
    std::wstring all; int skipped=0; bool first=true;
    for(auto& it:t){
        std::wstring s=it.kind==K_IMAGE?std::wstring():AsLines(it);
        if(s.empty()){ skipped++; continue; }
        if(!first) all+=L"\r\n"; all+=s; first=false;
    }
    if(skipped&&paste){
        if(t.size()>MAX_ONE_BY_ONE){
            g_confirm=true;
            std::wstring q=std::to_wstring(t.size())+L" clips are selected, but at most "+std::to_wstring(MAX_ONE_BY_ONE)
                +L" can be pasted one by one.\n\nPaste the first "+std::to_wstring(MAX_ONE_BY_ONE)+L"?";
            int a=MessageBoxW(g_win,q.c_str(),L"Clipboard Manager",MB_OKCANCEL|MB_ICONINFORMATION|MB_TOPMOST);
            g_confirm=false; SetFocus(g_edit);
            if(a!=IDOK) return;
            t.resize(MAX_ONE_BY_ONE); // the first ones picked
        }
        PasteInOrder(t,plain); return;
    }
    if(skipped){ // the clipboard holds one image at a time, so Copy cannot take them all
        g_confirm=true;
        std::wstring q=std::to_wstring(skipped)+L" selected clip(s), such as images, cannot be joined as text.";
        if(!first) q+=L"\n\nContinue without them?";
        int a=MessageBoxW(g_win,q.c_str(),L"Clipboard Manager",(first?MB_OK:MB_OKCANCEL)|MB_ICONINFORMATION|MB_TOPMOST);
        g_confirm=false; SetFocus(g_edit);
        if(first||a!=IDOK) return;
    }
    Send(TextData(all),paste);
}
static void Key(WORD vk,bool up){
    INPUT in={}; in.type=INPUT_KEYBOARD; in.ki.wVk=vk; in.ki.dwFlags=up?KEYEVENTF_KEYUP:0;
    SendInput(1,&in,sizeof in);
}
static void SendPaste(){
    Key(VK_SHIFT,true); Key(VK_CONTROL,false); Key('V',false); Key('V',true); Key(VK_CONTROL,true);
    SetTimer(g_main,3,700,NULL);
}
static DWORD FrontPid(){ DWORD pid=0; GetWindowThreadProcessId(GetForegroundWindow(),&pid); return pid; }
// stops a one-by-one paste and lets the old clipboard come back
static void AbortQueue(){ StopQueue(); SetTimer(g_main,3,700,NULL); }
// timer 2: the clipboard is ready, press Ctrl+V
static void PasteTick(){
    if(g_multi){
        DWORD pid=FrontPid(); if(!g_qpid) g_qpid=pid;
        if(pid!=g_qpid||pid==GetCurrentProcessId()){ AbortQueue(); return; } // user went elsewhere
    }
    SendPaste();
    if(g_queue.empty()) g_multi=false;
    else SetTimer(g_main,5,600,NULL); // give the program time to take this clip
}
// timer 5: load the next clip
static void NextClip(){
    if(g_queue.empty()) return;
    KillTimer(g_main,3); // no restoring in the middle
    // stop if the user switched programs or something else was copied
    if(FrontPid()!=g_qpid||GetClipboardOwner()!=g_main){ AbortQueue(); return; }
    Formats data=StepData(g_queue[0]);
    if(!data.empty()&&!SetClip(data)){ // clipboard busy: try again shortly
        if(++g_retry>20) AbortQueue(); else SetTimer(g_main,5,100,NULL);
        return;
    }
    g_retry=0; g_queue.erase(g_queue.begin());
    if(!data.empty()) SetTimer(g_main,2,100,NULL);
    else if(!g_queue.empty()) SetTimer(g_main,5,10,NULL); // deleted meanwhile: skip it
    else AbortQueue();
}
static void Restore(){
    if(g_restore&&GetClipboardSequenceNumber()==g_skipSeq) SetClip(g_backup);
    g_restore=false; g_backup.clear();
}
static void Delete(int v){
    if(g_confirm) return;
    // copies of the keys: a new clip can arrive while the question is open and shift the list
    std::vector<Item> t=Targets(v); if(t.empty()) return;
    if(g_warn){
        std::wstring q=t.size()==1?std::wstring(L"Are you sure you want to delete?")
            :L"Are you sure you want to delete "+std::to_wstring(t.size())+L" clips?";
        g_confirm=true;
        int a=MessageBoxW(g_win,q.c_str(),L"Clipboard Manager",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2|MB_TOPMOST);
        g_confirm=false; SetFocus(g_edit);
        if(a!=IDYES) return;
    }
    bool ok=true;
    for(int g=0;g<G_COUNT;g++){
        std::vector<ULONGLONG> ids;
        for(auto& it:t) if(it.grp==g) ids.push_back(it.id);
        if(!Remove(g,ids)) ok=false;
    }
    g_marks.clear(); Scan(); Apply(v);
    if(!ok) MessageBoxW(g_win,L"Could not delete all of the clips.",L"Clipboard Manager",MB_OK|MB_TOPMOST);
}
// saves all targets; if every one is already saved, unsaves them
static void Bookmark(int v){
    std::vector<Item> t=Targets(v); if(t.empty()) return;
    DWORD mark=0; for(auto& x:t) if(!x.mark) mark=1;
    for(auto& x:t){
        HANDLE h=GOpen(x.grp,true); if(h==INVALID_HANDLE_VALUE) continue;
        ULONGLONG off=x.off; Rec r;
        if(Find(h,x.id,off,r)&&WrAt(h,off+sizeof r+8,&mark,4))
            for(auto& it:g_items) if(it.grp==x.grp&&it.id==x.id) it.mark=mark;
        if(mark) SensSet(x.id,false); // Saved clips are never auto deleted
        CloseHandle(h);
    }
    Apply(v);
}
static int Sel(){ return (int)SendMessageW(g_list,LB_GETCURSEL,0,0); }
static int Sel();
static void FreeImage(){
    delete g_img; g_img=NULL; if(g_stm) g_stm->Release(); g_stm=NULL;
}
static void ClosePreview(){
    KillTimer(g_win,1); KillTimer(g_win,6); g_peek=false; g_xhot=g_xdown=false; ShowWindow(g_prev,SW_HIDE); SetWindowTextW(g_pedit,L""); g_ptext.clear(); FreeImage();
}
static void Status(){
    int n=(int)g_view.size(),all=(int)g_items.size(),s=(int)SendMessageW(g_list,LB_GETCURSEL,0,0);
    std::wstring t=L"  ";
    if(!n) t+=L"No items";
    else t+=std::to_wstring(s+1)+L" / "+std::to_wstring(n)+(n==1?L" item":L" items");
    if(n!=all) t+=L"   (total "+std::to_wstring(all)+L")";
    if(!g_marks.empty()) t+=L"   "+std::to_wstring(g_marks.size())+L" selected";
    SetWindowTextW(g_status,t.c_str());
    int saved=0; for(auto& it:g_items) if(it.mark) saved++;
    SetWindowTextW(g_saved,(L"[Pinned "+std::to_wstring(saved)+L"]").c_str());
}
// the preview scrollbar is shown only when the text does not fit
static void FitScroll(){
    ShowScrollBar(g_pedit,SB_VERT,FALSE);
    HDC dc=GetDC(g_pedit); HGDIOBJ old=SelectObject(dc,g_font);
    TEXTMETRICW tm; GetTextMetricsW(dc,&tm); SelectObject(dc,old); ReleaseDC(g_pedit,dc);
    RECT r; GetClientRect(g_pedit,&r);
    if((int)SendMessageW(g_pedit,EM_GETLINECOUNT,0,0)*tm.tmHeight>r.bottom){
        ShowScrollBar(g_pedit,SB_VERT,TRUE); SetWindowTextW(g_pedit,g_ptext.c_str());
    }
}
static void QueuePreview(){ Status(); if((g_auto||g_peek)&&IsWindowVisible(g_win)) SetTimer(g_win,1,80,NULL); }
static std::wstring IniPath(){ return g_dir+L"\\settings.ini"; }
static void ShowPreview(int v){
    if(v<0||v>=(int)g_view.size()){ ClosePreview(); return; }
    Bytes f; if(!ReadClip(g_items[g_view[v]].grp,g_items[g_view[v]].id,g_items[g_view[v]].off,f,200u*1024*1024)||f.size()<16) return;
    FreeImage(); std::wstring text;
    size_t pos=16+(size_t)((DWORD*)f.data())[3]*2;
    while(pos+8<=f.size()){
        DWORD tag,n; memcpy(&tag,&f[pos],4); memcpy(&n,&f[pos+4],4); pos+=8;
        if(n>f.size()-pos) break;
        const BYTE* d=f.data()+pos; pos+=n;
        if(tag==P_TEXT){
            const wchar_t* t=(const wchar_t*)d; size_t len=std::min<size_t>(n/2,200000);
            for(size_t i=0;i<len;i++){ if(t[i]==L'\n'&&(i==0||t[i-1]!=L'\r')) text+=L'\r'; text+=t[i]; }
        } else if(tag==P_FILES&&n>=20){
            DWORD off; memcpy(&off,d,4); if(off>=n) continue;
            const wchar_t* t=(const wchar_t*)(d+off); size_t len=(n-off)/2,i=0;
            while(i<len&&t[i]){ size_t l=wcsnlen(t+i,len-i); text.append(t+i,l); text+=L"\r\n"; i+=l+1; }
        } else if(tag==P_PNG){
            g_stm=SHCreateMemStream(d,n);
            if(g_stm) Gdi(), g_img=new Gdiplus::Bitmap(g_stm);
        }
    }
    std::wstring cap=L"Preview";
    if(g_img) cap=L"Image "+std::to_wstring(g_img->GetWidth())+L" x "+std::to_wstring(g_img->GetHeight());
    if(g_surf) cap+=L"   "+std::to_wstring(v+1)+L" / "+std::to_wstring(g_view.size());
    SetWindowTextW(g_prev,cap.c_str()); g_ptext=text; SetWindowTextW(g_pedit,text.c_str());
    ShowWindow(g_pedit,g_img?SW_HIDE:SW_SHOW);
    RECT h={0,0,0,0}; POINT p={0,0};
    if(g_surf) GetCursorPos(&p); else GetWindowRect(g_win,&h);
    MONITORINFO mi={sizeof mi};
    GetMonitorInfoW(g_surf?MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST):MonitorFromWindow(g_win,MONITOR_DEFAULTTONEAREST),&mi);
    RECT a=mi.rcWork; int x,y;
    // own saved size, independent of the main window
    int cx=GetPrivateProfileIntW(L"Preview",L"W",0,IniPath().c_str()),cy=GetPrivateProfileIntW(L"Preview",L"H",0,IniPath().c_str());
    if(cx<=0) cx=460;
    if(cy<=0) cy=g_surf?520:h.bottom-h.top;
    cx=std::max(cx,300); cy=std::max(cy,300); // never below 300x300
    cx=std::min<int>(cx,a.right-a.left); cy=std::min<int>(cy,a.bottom-a.top);
    if(g_surf){ // only the preview, next to the mouse
        x=std::max<int>(a.left,std::min<int>(p.x,a.right-cx)); y=std::max<int>(a.top,std::min<int>(p.y,a.bottom-cy));
    } else {
        y=std::max<int>(a.top,std::min<int>(h.top,a.bottom-cy)); x=h.right+4;
        if(x+cx>a.right) x=h.left-cx-4;
        if(x<a.left) x=std::max<int>(a.left,std::min<int>(h.right,a.right)-cx-24); // no room beside: overlap the right side
    }
    g_bare=g_surf||(g_peek&&!g_auto);
    SetWindowPos(g_prev,HWND_TOPMOST,x,y,cx,cy,SWP_SHOWWINDOW|SWP_NOACTIVATE);
    RECT pc; GetClientRect(g_prev,&pc); MoveWindow(g_pedit,0,BarH(),pc.right,pc.bottom-BarH(),TRUE); // the size may not have changed
    if(g_tip){ TOOLINFOW ti={}; ti.cbSize=TTTOOLINFOW_V1_SIZE; ti.hwnd=g_prev; ti.uId=1; ti.rect=CloseRect(g_prev); SendMessageW(g_tip,TTM_NEWTOOLRECTW,0,(LPARAM)&ti); }
    if(!g_img) FitScroll();
    InvalidateRect(g_prev,NULL,TRUE);
}
// 1px light outline for dark mode: a click-through window laid over the frame edge
// (Windows 10 has no border color setting, and the title bar can't be painted on)
static HWND g_bwin,g_bprev;
static void Border(HWND w){
    HWND b=w==g_win?g_bwin:g_bprev; if(!b) return;
    if(!g_dark||!IsWindowVisible(w)||IsIconic(w)||IsZoomed(w)){ ShowWindow(b,SW_HIDE); return; }
    RECT wr,c; GetWindowRect(w,&wr); GetClientRect(w,&c); MapWindowPoints(w,NULL,(POINT*)&c,2);
    int x=c.left-1,y=wr.top,cx=c.right-c.left+2,cy=c.bottom+1-wr.top;
    HRGN r=CreateRectRgn(0,0,cx,cy),in=CreateRectRgn(1,1,cx-1,cy-1);
    CombineRgn(r,r,in,RGN_DIFF); DeleteObject(in); SetWindowRgn(b,r,TRUE);
    HWND above=GetWindow(w,GW_HWNDPREV); UINT f=SWP_NOACTIVATE|SWP_SHOWWINDOW;
    if(above==b) f|=SWP_NOZORDER; // already directly above its window
    SetWindowPos(b,above?above:HWND_TOPMOST,x,y,cx,cy,f);
}
static LRESULT CALLBACK PrevEdit(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_KEYDOWN&&(wp==VK_SPACE||wp==VK_ESCAPE)){ SetForegroundWindow(g_win); if(wp==VK_ESCAPE) ShowWindow(g_win,SW_HIDE); return 0; }
    return CallWindowProcW(g_oldP,w,m,wp,lp);
}
static LRESULT CALLBACK PrevProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    switch(m){
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: return Colors(wp);
    case WM_ERASEBKGND:{ RECT e; GetClientRect(w,&e); FillRect((HDC)wp,&e,g_brush); return 1; }
    case WM_SIZE:
        if(g_tip){ TOOLINFOW ti={}; ti.cbSize=TTTOOLINFOW_V1_SIZE; ti.hwnd=w; ti.uId=1; ti.rect=CloseRect(w); SendMessageW(g_tip,TTM_NEWTOOLRECTW,0,(LPARAM)&ti); }
        if(g_pedit){ MoveWindow(g_pedit,0,BarH(),LOWORD(lp),HIWORD(lp)-BarH(),TRUE); if(!g_img) FitScroll(); InvalidateRect(w,NULL,TRUE); }
        return 0;
    case WM_WINDOWPOSCHANGED: Border(w); break; // DefWindowProc still sends WM_SIZE
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize={300,300}; return 0;
    case WM_ENTERSIZEMOVE:{ RECT r; GetWindowRect(w,&r); g_psize={r.right-r.left,r.bottom-r.top}; return 0; }
    case WM_EXITSIZEMOVE:{
        RECT r; GetWindowRect(w,&r); int cx=r.right-r.left,cy=r.bottom-r.top;
        if(cx!=g_psize.cx||cy!=g_psize.cy){ // resized, not just moved
            std::wstring ini=g_dir+L"\\settings.ini";
            WritePrivateProfileStringW(L"Preview",L"W",std::to_wstring(cx).c_str(),ini.c_str());
            WritePrivateProfileStringW(L"Preview",L"H",std::to_wstring(cy).c_str(),ini.c_str());
        }
        return 0; }
    case WM_ACTIVATE: if(LOWORD(wp)==WA_INACTIVE&&(HWND)lp!=g_win&&!g_confirm){ if(g_stay) SetTimer(g_win,5,60,NULL); else ShowWindow(g_win,SW_HIDE); } return 0;
    case WM_CLOSE: ClosePreview(); return 0;
    case WM_NCCALCSIZE:{ // keep the side and bottom resize frame, drop the native caption
        RECT* r=(RECT*)lp; LONG top=r->top; DefWindowProcW(w,m,wp,lp); r->top=top; return 0; }
    case WM_NCHITTEST:{
        LRESULT h=DefWindowProcW(w,m,wp,lp); if(h!=HTCLIENT) return h;
        POINT p={(short)LOWORD(lp),(short)HIWORD(lp)}; ScreenToClient(w,&p); RECT c; GetClientRect(w,&c);
        if(p.y<5) return p.x<8?HTTOPLEFT:p.x>=c.right-8?HTTOPRIGHT:HTTOP;
        RECT x=CloseRect(w); return p.y<BarH()&&!PtInRect(&x,p)?HTCAPTION:HTCLIENT; }
    case WM_MOUSEMOVE:{
        POINT p={(short)LOWORD(lp),(short)HIWORD(lp)}; RECT x=CloseRect(w); bool hot=PtInRect(&x,p)!=0;
        if(hot!=g_xhot){ g_xhot=hot; InvalidateRect(w,&x,FALSE);
            if(hot){ TRACKMOUSEEVENT t={sizeof t,TME_LEAVE,w,0}; TrackMouseEvent(&t); } }
        return 0; }
    case WM_MOUSELEAVE:{ g_xhot=false; RECT x=CloseRect(w); InvalidateRect(w,&x,FALSE); return 0; }
    case WM_LBUTTONDOWN:{ POINT p={(short)LOWORD(lp),(short)HIWORD(lp)}; RECT x=CloseRect(w);
        if(PtInRect(&x,p)){ g_xdown=true; SetCapture(w); InvalidateRect(w,&x,FALSE); } return 0; }
    case WM_LBUTTONUP:{ if(!g_xdown) return 0; g_xdown=false; ReleaseCapture();
        POINT p={(short)LOWORD(lp),(short)HIWORD(lp)}; RECT x=CloseRect(w);
        if(PtInRect(&x,p)) ClosePreview(); else InvalidateRect(w,&x,FALSE); return 0; }
    case WM_PAINT:{
        PAINTSTRUCT ps; HDC dc=BeginPaint(w,&ps); RECT r; GetClientRect(w,&r);
        FillRect(dc,&r,g_brush);
        if(g_img&&g_img->GetWidth()&&g_img->GetHeight()){
            double iw=g_img->GetWidth(),ih=g_img->GetHeight(),z=std::min(1.0,std::min((r.right-12)/iw,(r.bottom-BarH()-12)/ih));
            int dw=(int)(iw*z),dh=(int)(ih*z);
            Gdiplus::Graphics g(dc); g.DrawImage(g_img,(r.right-dw)/2,BarH()+(r.bottom-BarH()-dh)/2,dw,dh);
        }
        if(!g_bare){
        SetBkMode(dc,TRANSPARENT); SetTextColor(dc,FG());
        wchar_t cap[100]=L""; GetWindowTextW(w,cap,100);
        HGDIOBJ of=SelectObject(dc,g_font); RECT t={8,0,r.right-XW-4,TH};
        DrawTextW(dc,cap,-1,&t,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX); SelectObject(dc,of);
        RECT x=CloseRect(w); COLORREF xc=FG();
        if(g_xhot||g_xdown){ HBRUSH br=CreateSolidBrush(g_xdown?RGB(180,20,30):RGB(232,17,35)); FillRect(dc,&x,br); DeleteObject(br); xc=RGB(255,255,255); }
        HPEN pen=CreatePen(PS_SOLID,1,xc); HGDIOBJ op=SelectObject(dc,pen);
        int mx=(x.left+x.right)/2-4,my=TH/2-4;
        MoveToEx(dc,mx,my,NULL); LineTo(dc,mx+9,my+9); MoveToEx(dc,mx+8,my,NULL); LineTo(dc,mx-1,my+9);
        SelectObject(dc,op); DeleteObject(pen);
        }
        EndPaint(w,&ps); return 0; }
    }
    return DefWindowProcW(w,m,wp,lp);
}
static void Redraw(){ InvalidateRect(g_list,NULL,TRUE); Status(); }
static void Unmark(){ if(!g_marks.empty()){ g_marks.clear(); Redraw(); } }
static void Mark(int v){ const Item& it=g_items[g_view[v]]; if(!Order(it)) g_marks.push_back({it.grp,it.id}); }
// Ctrl+click toggles one row, Shift+click selects from the highlighted row to the clicked one
static void ClickMark(int v,bool range){
    if(v<0||v>=(int)g_view.size()) return;
    int cur=Sel(); bool has=cur>=0&&cur<(int)g_view.size();
    if(range){
        if(!has) cur=v;
        g_marks.clear();
        for(int i=cur,step=v>=cur?1:-1;;i+=step){ Mark(i); if(i==v) break; }
        // the highlighted row stays put as the start of the range
    } else {
        if(g_marks.empty()&&g_picked&&has&&cur!=v) Mark(cur);
        int n=Order(g_items[g_view[v]]);
        if(n) g_marks.erase(g_marks.begin()+n-1); else Mark(v);
        SendMessageW(g_list,LB_SETCURSEL,v,0); QueuePreview();
    }
    g_picked=true; Redraw();
}
// Ctrl+A: in a search box with text, the first press selects the text, the next one every listed clip
static void SelectAll(bool edit){
    int len=GetWindowTextLengthW(g_edit);
    if(edit&&len){
        DWORD a=0,b=0; SendMessageW(g_edit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
        if(a!=0||(int)b!=len){ Unmark(); SendMessageW(g_edit,EM_SETSEL,0,-1); return; }
        SendMessageW(g_edit,EM_SETSEL,len,len); // so Delete and Ctrl+C now act on the clips
    }
    g_marks.clear(); g_marks.reserve(g_view.size());
    for(int i:g_view) g_marks.push_back({g_items[i].grp,g_items[i].id});
    Redraw();
}
static void SetFilter(int f){
    g_filter=f; SendMessageW(g_drop,CB_SETCURSEL,f,0); InvalidateRect(g_drop,NULL,TRUE); Apply(0);
}
// thin line scroll bar in place of the wide Windows one (history list and About guide)
struct ThinBar { int (*top)(); int (*rows)(); int (*total)(); void (*to)(int); int grab; bool over; };
static int Px(int v); // export.h
static int MaxTop(const ThinBar* b){ return std::max(0,b->total()-b->rows()); }
static RECT ThumbRect(HWND w,const ThinBar* b){
    RECT c; GetClientRect(w,&c); int max=MaxTop(b); if(!max){ SetRectEmpty(&c); return c; }
    int h=std::max(Px(28),MulDiv(c.bottom,b->rows(),max+b->rows())),y=MulDiv(c.bottom-h,std::min(b->top(),max),max);
    RECT t={0,y,c.right,y+h}; return t;
}
static LRESULT CALLBACK ThinProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    ThinBar* b=(ThinBar*)GetWindowLongPtrW(w,GWLP_USERDATA);
    if(!b) return DefWindowProcW(w,m,wp,lp);
    int y=(short)HIWORD(lp);
    switch(m){
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps; HDC dc=BeginPaint(w,&ps); RECT c; GetClientRect(w,&c); FillRect(dc,&c,g_brush);
        RECT t=ThumbRect(w,b);
        if(!IsRectEmpty(&t)){
            bool hot=b->over||b->grab>=0; int wd=Px(hot?5:3); t.left=(c.right-wd)/2; t.right=t.left+wd;
            HBRUSH br=CreateSolidBrush(g_dark?(hot?RGB(170,170,170):RGB(115,115,115)):(hot?RGB(110,110,110):RGB(165,165,165)));
            HGDIOBJ ob=SelectObject(dc,br),op=SelectObject(dc,GetStockObject(NULL_PEN));
            RoundRect(dc,t.left,t.top,t.right+1,t.bottom+1,wd,wd);
            SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(br);
        }
        EndPaint(w,&ps); return 0; }
    case WM_LBUTTONDOWN:{
        RECT t=ThumbRect(w,b); if(IsRectEmpty(&t)) return 0;
        if(y<t.top) b->to(b->top()-b->rows());
        else if(y>=t.bottom) b->to(b->top()+b->rows());
        else { b->grab=y-t.top; SetCapture(w); }
        InvalidateRect(w,NULL,FALSE); return 0; }
    case WM_MOUSEMOVE:
        if(!b->over){ b->over=true; TRACKMOUSEEVENT e={sizeof e,TME_LEAVE,w,0}; TrackMouseEvent(&e); InvalidateRect(w,NULL,FALSE); }
        if(b->grab>=0){
            RECT c; GetClientRect(w,&c); RECT t=ThumbRect(w,b); int room=c.bottom-(t.bottom-t.top);
            if(room>0) b->to(MulDiv(std::max(0,std::min(y-b->grab,room)),MaxTop(b),room));
        }
        return 0;
    case WM_MOUSELEAVE: b->over=false; InvalidateRect(w,NULL,FALSE); return 0;
    case WM_LBUTTONUP: if(b->grab>=0) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: b->grab=-1; InvalidateRect(w,NULL,FALSE); return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
static HWND NewThinBar(HWND parent,ThinBar* b,int x,int y,int cx,int cy){
    HINSTANCE hi=GetModuleHandleW(NULL);
    WNDCLASSW c={}; c.lpfnWndProc=ThinProc; c.hInstance=hi; c.lpszClassName=L"ClipboardManagerThin";
    c.hCursor=LoadCursor(NULL,IDC_ARROW); RegisterClassW(&c);
    b->grab=-1; b->over=false;
    HWND w=CreateWindowW(c.lpszClassName,L"",WS_CHILD|WS_VISIBLE,x,y,cx,cy,parent,NULL,hi,NULL);
    SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)b); return w;
}
// history list: rows are counted in items
static const int BARW=9,STH=22; // scroll bar width, status bar height
static HWND g_lbar;
static int g_lwheel=0,g_ltop=0,g_lcount=0,g_lrows=0;
static int ListTop(){ return (int)CallWindowProcW(g_oldList,g_list,LB_GETTOPINDEX,0,0); }
static int ListCount(){ return (int)CallWindowProcW(g_oldList,g_list,LB_GETCOUNT,0,0); }
static int ListRows(){ RECT c; GetClientRect(g_list,&c); return std::max(1,(int)c.bottom/28); }
static void ListTo(int top){ SendMessageW(g_list,LB_SETTOPINDEX,std::max(0,std::min(top,ListCount()-ListRows())),0); }
static ThinBar g_lthin={ListTop,ListRows,ListCount,ListTo,-1,false};
static void SyncBar(){ // repaint only when the position or length changed
    if(!g_lbar) return;
    int t=ListTop(),n=ListCount(),r=ListRows();
    if(t!=g_ltop||n!=g_lcount||r!=g_lrows){ g_ltop=t; g_lcount=n; g_lrows=r; InvalidateRect(g_lbar,NULL,FALSE); }
}
// darker strip under the list
static COLORREF SBG(){ return g_dark?RGB(18,18,18):RGB(225,225,225); }
static HBRUSH StatusBrush(){ static HBRUSH d=CreateSolidBrush(RGB(18,18,18)),l=CreateSolidBrush(RGB(225,225,225)); return g_dark?d:l; }
static COLORREF Line(){ return g_dark?RGB(100,100,100):RGB(160,160,160); }
// filter drop-down: a real combo box, with the closed face painted in the theme colors
static LRESULT CALLBACK DropProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_ERASEBKGND) return 1;
    if(m==WM_PAINT){
        PAINTSTRUCT ps; HDC dc=BeginPaint(w,&ps); RECT r; GetClientRect(w,&r);
        FillRect(dc,&r,g_brush);
        HBRUSH br=CreateSolidBrush(Line()); FrameRect(dc,&r,br); DeleteObject(br);
        HGDIOBJ of=SelectObject(dc,g_font); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,FG());
        r.left+=8; r.right-=8;
        DrawTextW(dc,FILTERS[g_filter],-1,&r,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
        DrawTextW(dc,L"\u25BE",-1,&r,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        SelectObject(dc,of); EndPaint(w,&ps); return 0;
    }
    LRESULT res=CallWindowProcW(g_oldDrop,w,m,wp,lp);
    // the standard control also draws outside WM_PAINT, so paint over that
    if(m==WM_LBUTTONDOWN||m==WM_LBUTTONUP||m==WM_MOUSEMOVE||m==WM_MOUSELEAVE||m==WM_SETFOCUS||m==WM_KILLFOCUS||m==WM_KEYDOWN||m==CB_SETCURSEL||m==CB_SHOWDROPDOWN){
        InvalidateRect(w,NULL,FALSE); UpdateWindow(w); }
    return res;
}
static LRESULT CALLBACK DropListProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    LRESULT res=CallWindowProcW(g_oldDropList,w,m,wp,lp);
    if(m==WM_NCPAINT){ // theme colored 1px frame around the open list
        HDC dc=GetWindowDC(w); RECT r; GetWindowRect(w,&r); OffsetRect(&r,-r.left,-r.top);
        HBRUSH br=CreateSolidBrush(Line()); FrameRect(dc,&r,br); DeleteObject(br); ReleaseDC(w,dc);
    }
    return res;
}
static bool HandleKey(WPARAM k,bool edit){
    bool ctrl=GetKeyState(VK_CONTROL)<0, shift=GetKeyState(VK_SHIFT)<0;
    g_eat=false;
    if(k==VK_UP||k==VK_DOWN||k==VK_PRIOR||k==VK_NEXT){ g_nav=true; g_picked=true; Unmark(); }
    else if(!edit&&(k==VK_HOME||k==VK_END)){ g_picked=true; Unmark(); }
    if(k==VK_RETURN) Use(Sel(),true,shift);
    else if(k==VK_ESCAPE&&!g_marks.empty()) Unmark(); // first Esc only drops the selection
    else if(k==VK_ESCAPE){ ShowWindow(g_win,SW_HIDE); SetForegroundWindow(g_target); }
    else if(k==VK_TAB) SetFilter((g_filter+(shift?6:1))%7);
    else if(ctrl&&k=='B') Bookmark(Sel());
    else if(ctrl&&k=='A') SelectAll(edit);
    else if(k==VK_SPACE&&!ctrl&&!g_auto&&(!edit||g_nav||!GetWindowTextLengthW(g_edit))){ // hold to peek
        g_eat=true;
        if(!g_peek&&Sel()>=0){ g_peek=true; ShowPreview(Sel()); if(g_peek) SetTimer(g_win,6,30,NULL); }
    }
    else if(edit&&(k==VK_UP||k==VK_DOWN||k==VK_PRIOR||k==VK_NEXT)) SendMessageW(g_list,WM_KEYDOWN,k,0);
    else {
        DWORD a=0,b=0; SendMessageW(g_edit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
        if(k==VK_DELETE&&(!edit||(a==b&&(int)b==GetWindowTextLengthW(g_edit)))) Delete(Sel());
        else if(ctrl&&k=='C'&&(!edit||a==b)) Use(Sel(),false,false);
        else return false;
    }
    return true;
}
static LRESULT CALLBACK EditProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_KEYDOWN&&HandleKey(wp,true)) return 0;
    if(m==WM_CHAR&&(wp==13||wp==27||wp==9||wp==2||wp==1||(wp==32&&g_eat))) return 0;
    return CallWindowProcW(g_oldEdit,w,m,wp,lp);
}
static bool CanExport(const std::vector<Item>& t); // export.h
static void ExportClips(HWND owner,std::vector<Item> t);
static void Menu(int v){
    POINT p; GetCursorPos(&p); HMENU mn=CreatePopupMenu();
    size_t n=g_marks.size(); std::wstring c2=n>1?L" "+std::to_wstring(n)+L" clips":L"";
    const wchar_t* t[]={L"Paste",L"Paste as plain text",L"Copy",L"Pin",L"Delete"};
    std::vector<Item> ex=Targets(v); // copied before a new clip can shift the list
    bool pinned=!ex.empty(); for(auto& x:ex) if(!x.mark) pinned=false;
    if(pinned) t[3]=L"Unpin";
    for(int i=0;i<5;i++){
        if(n>1&&i==1) continue; // no plain-text choice for several clips
        AppendMenuW(mn,MF_STRING,i+1,(std::wstring(t[i])+c2).c_str());
    }
    if(CanExport(ex)) AppendMenuW(mn,MF_STRING,6,(L"Save"+c2+L"...").c_str());
    // Sensitive covers the clips that are not Saved; greyed when all of them are Saved
    size_t open=0,sens=0; for(auto& x:ex) if(!x.mark){ open++; if(IsSens(x.id)) sens++; }
    bool undo=open&&sens==open;
    AppendMenuW(mn,MF_STRING|(open?0:MF_GRAYED),7,((undo?std::wstring(L"Unsensitive"):std::wstring(L"Sensitive (30 min)"))+c2).c_str());
    int c=TrackPopupMenu(mn,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,g_win,NULL); DestroyMenu(mn);
    if(c==7){ for(auto& x:ex) if(!x.mark) SensSet(x.id,!undo); SensPurge(); return; }
    if(c==1||c==2) Use(v,true,c==2); else if(c==3) Use(v,false,false); else if(c==4) Bookmark(v); else if(c==5) Delete(v); else if(c==6) ExportClips(g_win,ex);
}
static LRESULT ListMsg(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_MOUSEWHEEL){ // a list without its own scroll bar: scroll it here
        UINT n=3; SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&n,0);
        g_lwheel+=GET_WHEEL_DELTA_WPARAM(wp)*(n==WHEEL_PAGESCROLL?ListRows():(int)n);
        int lines=g_lwheel/WHEEL_DELTA; g_lwheel-=lines*WHEEL_DELTA;
        if(lines) ListTo(ListTop()-lines);
        return 0;
    }
    if(m==WM_KEYDOWN&&HandleKey(wp,false)) return 0;
    if(m==WM_CHAR){ if(wp>32||wp==8){ SetFocus(g_edit); SendMessageW(g_edit,WM_CHAR,wp,lp); } return 0; }
    if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK){
        DWORD r=(DWORD)SendMessageW(w,LB_ITEMFROMPOINT,0,lp);
        if(wp&(MK_CONTROL|MK_SHIFT)){ // handled here, so a fast second click never pastes
            SetFocus(g_edit);
            if(!HIWORD(r)) ClickMark(LOWORD(r),(wp&MK_SHIFT)!=0);
            return 0;
        }
        if(!HIWORD(r)){ g_picked=true; Unmark(); }
    }
    if(m==WM_MBUTTONUP||m==WM_RBUTTONUP){
        DWORD r=(DWORD)SendMessageW(w,LB_ITEMFROMPOINT,0,lp);
        if(!HIWORD(r)){
            // on a selected row the action covers the whole selection; elsewhere it drops it
            if((int)LOWORD(r)<(int)g_view.size()&&!Order(g_items[g_view[LOWORD(r)]])) Unmark();
            SendMessageW(w,LB_SETCURSEL,LOWORD(r),0); Status();
            if(m==WM_MBUTTONUP) Use(LOWORD(r),false,false); else Menu(LOWORD(r));
        }
        return 0;
    }
    return CallWindowProcW(g_oldList,w,m,wp,lp);
}
static LRESULT CALLBACK ListProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    LRESULT res=ListMsg(w,m,wp,lp);
    SyncBar(); // keys, wheel, filtering and drag selecting
    return res;
}
// called before the window hides, so maximized state is still readable
static void SavePlace(){
    WINDOWPLACEMENT w={sizeof w}; if(!GetWindowPlacement(g_win,&w)) return;
    RECT r=w.rcNormalPosition; bool mx=IsZoomed(g_win)||(IsIconic(g_win)&&(w.flags&WPF_RESTORETOMAXIMIZED));
    const wchar_t* k[]={L"X",L"Y",L"W",L"H",L"Max"}; int v[]={r.left,r.top,r.right-r.left,r.bottom-r.top,mx};
    for(int i=0;i<5;i++) WritePrivateProfileStringW(L"Window",k[i],std::to_wstring(v[i]).c_str(),IniPath().c_str());
}
static void Place(){
    if(IsWindowVisible(g_win)){ if(IsIconic(g_win)) ShowWindow(g_win,SW_RESTORE); return; }
    auto get=[](const wchar_t* k){ return (int)GetPrivateProfileIntW(L"Window",k,0,IniPath().c_str()); };
    int x=get(L"X"),y=get(L"Y"),cx=get(L"W"),cy=get(L"H"); RECT r={x,y,x+cx,y+cy};
    if(cx>0&&cy>0&&MonitorFromRect(&r,MONITOR_DEFAULTTONULL)){
        WINDOWPLACEMENT w={sizeof w}; w.rcNormalPosition=r; w.showCmd=get(L"Max")?SW_SHOWMAXIMIZED:SW_SHOWNORMAL;
        SetWindowPlacement(g_win,&w);
    } else { // first run, or that monitor is gone: open at the mouse
        POINT p; GetCursorPos(&p);
        MONITORINFO mi={sizeof mi}; GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi);
        RECT a=mi.rcWork; if(p.x+380>a.right) p.x=a.right-380; if(p.y+520>a.bottom) p.y=a.bottom-520;
        SetWindowPos(g_win,NULL,p.x,p.y,380,520,SWP_NOZORDER|SWP_SHOWWINDOW);
    }
}
static LRESULT CALLBACK WinProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    switch(m){
    case WM_SIZE:{
        if(wp==SIZE_MINIMIZED){ ClosePreview(); return 0; }
        int cx=LOWORD(lp),cy=HIWORD(lp);
        { HDC dc=GetDC(g_edit); HGDIOBJ o=SelectObject(dc,g_font); TEXTMETRICW tm; GetTextMetricsW(dc,&tm); SelectObject(dc,o); ReleaseDC(g_edit,dc);
          MoveWindow(g_edit,12,6+(24-tm.tmHeight)/2,cx-114,tm.tmHeight,TRUE); } // borderless, centred inside the painted frame
        InvalidateRect(w,NULL,TRUE); MoveWindow(g_drop,cx-92,6,86,200,TRUE); // the height includes the open list
        MoveWindow(g_list,0,36,cx-BARW-1,cy-37-STH,TRUE); MoveWindow(g_lbar,cx-BARW-1,36,BARW,cy-37-STH,TRUE); SyncBar();
        MoveWindow(g_status,0,cy-STH,cx-112,STH,TRUE); MoveWindow(g_saved,cx-112,cy-STH,106,STH,TRUE);
        InvalidateRect(w,NULL,TRUE); InvalidateRect(g_list,NULL,TRUE); QueuePreview(); return 0; }
    case WM_WINDOWPOSCHANGED: Border(w); break;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize={275,300}; return 0;
    case WM_EXITSIZEMOVE: QueuePreview(); return 0;
    case WM_SETFOCUS: SetFocus(g_edit); return 0;
    case WM_ACTIVATE: if(LOWORD(wp)==WA_INACTIVE){ if(g_confirm) return 0; if(g_stay) SetTimer(w,5,60,NULL); else if((HWND)lp!=g_prev&&!HIWORD(wp)&&!IsIconic(w)) ShowWindow(w,SW_HIDE); } else SetFocus(g_edit); return 0;
    case WM_CLOSE: ShowWindow(w,SW_HIDE); return 0;
    case WM_SHOWWINDOW: if(!wp){
            SendMessageW(g_drop,CB_SHOWDROPDOWN,FALSE,0);
            SavePlace();
            g_marks.clear();
            ClosePreview(); SendMessageW(g_list,LB_SETCOUNT,0,0);
            std::vector<int>().swap(g_view); for(auto& it:g_items){ std::wstring().swap(it.body); it.loaded=false; }
            GdiDone();
            SetProcessWorkingSetSize(GetCurrentProcess(),(SIZE_T)-1,(SIZE_T)-1);
        } break;
    case WM_TIMER: if(wp==5){ KillTimer(w,5); Track(GetForegroundWindow()); return 0; }
        if(wp==6){ if(GetAsyncKeyState(VK_SPACE)>=0){ ClosePreview(); GdiDone(); } return 0; }
        KillTimer(w,1); if((g_auto||g_peek)&&IsWindowVisible(g_win)&&!IsIconic(g_win)) ShowPreview(Sel()); return 0;
    case WM_CTLCOLORSTATIC:
        if((HWND)lp==g_status||(HWND)lp==g_saved){ SetTextColor((HDC)wp,FG()); SetBkColor((HDC)wp,SBG()); return (LRESULT)StatusBrush(); }
        return Colors(wp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: return Colors(wp);
    case WM_MOUSEWHEEL: SendMessageW(g_list,m,wp,lp); return 0; // wheel over the bar or status
    case WM_ERASEBKGND:{ RECT e; GetClientRect(w,&e); FillRect((HDC)wp,&e,g_brush);
        RECT foot={0,e.bottom-STH,e.right,e.bottom}; FillRect((HDC)wp,&foot,StatusBrush());
        RECT line={0,e.bottom-STH-1,e.right,e.bottom-STH}; // top border of the status area
        HBRUSH br=CreateSolidBrush(g_dark?RGB(100,100,100):RGB(180,180,180)); FillRect((HDC)wp,&line,br); DeleteObject(br);
        RECT sb={6,6,e.right-96,30}; // flat 1px frame of the search box
        br=CreateSolidBrush(g_dark?RGB(100,100,100):RGB(160,160,160)); FrameRect((HDC)wp,&sb,br); DeleteObject(br);
        return 1; }
    case WM_LBUTTONDOWN:{ POINT p={(short)LOWORD(lp),(short)HIWORD(lp)}; RECT c; GetClientRect(w,&c); RECT sb={6,6,c.right-96,30};
        if(PtInRect(&sb,p)) SetFocus(g_edit); return 0; } // padding around the text
    case WM_MEASUREITEM: ((MEASUREITEMSTRUCT*)lp)->itemHeight=28; return TRUE;
    case WM_COMMAND:
        if((HWND)lp==g_list&&HIWORD(wp)==LBN_DBLCLK) Act(Sel(),true,false);
        else if((HWND)lp==g_edit&&HIWORD(wp)==EN_CHANGE){ g_nav=false; Apply(0); }
        else if((HWND)lp==g_list&&HIWORD(wp)==LBN_SELCHANGE){ g_nav=true; QueuePreview(); }
        else if((HWND)lp==g_drop&&HIWORD(wp)==CBN_SELENDOK) SetFilter((int)SendMessageW(g_drop,CB_GETCURSEL,0,0));
        else if((HWND)lp==g_drop&&HIWORD(wp)==CBN_CLOSEUP) PostMessageW(w,WM_APP+8,0,0);
        return 0;
    case WM_APP+8: // the list closed: typing goes to the search box again
        SendMessageW(g_drop,CB_SETCURSEL,g_filter,0); if(GetFocus()==g_drop) SetFocus(g_edit); return 0;
    case WM_DRAWITEM:{
        DRAWITEMSTRUCT* d=(DRAWITEMSTRUCT*)lp;
        if(d->CtlType==ODT_COMBOBOX){ // one row of the filter list
            if(d->itemID>=7) return TRUE;
            bool s=(d->itemState&ODS_SELECTED)!=0; RECT r=d->rcItem;
            FillRect(d->hDC,&r,s?GetSysColorBrush(COLOR_HIGHLIGHT):g_brush);
            SetBkMode(d->hDC,TRANSPARENT); SetTextColor(d->hDC,s?GetSysColor(COLOR_HIGHLIGHTTEXT):FG());
            r.left+=8; DrawTextW(d->hDC,FILTERS[d->itemID],-1,&r,DT_LEFT|DT_VCENTER|DT_SINGLELINE); return TRUE;
        }
        if(d->itemID>=g_view.size()) return TRUE;
        const Item& it=g_items[g_view[d->itemID]]; int num=Order(it); bool s=g_marks.empty()?(d->itemState&ODS_SELECTED)!=0:num!=0;
        FillRect(d->hDC,&d->rcItem,s?GetSysColorBrush(COLOR_HIGHLIGHT):g_brush);
        RECT r=d->rcItem; SetBkMode(d->hDC,TRANSPARENT);
        KindIcon(d->hDC,r.left+10,(r.top+r.bottom-16)/2,it.kind==K_TEXT||it.kind==K_RICH?TextIcon(it.title,it.kind):it.kind,s);
        r.left+=36; r.right-=24;
        if(it.mark){ RECT m={r.right,r.top,r.right+20,r.bottom}; SetTextColor(d->hDC,RGB(234,179,8)); DrawTextW(d->hDC,L"\u2605",-1,&m,DT_CENTER|DT_VCENTER|DT_SINGLELINE); } SetTextColor(d->hDC,s?GetSysColor(COLOR_HIGHLIGHTTEXT):FG());
        if(num){ RECT o={r.right-30,r.top,r.right,r.bottom}; std::wstring x=std::to_wstring(num);
            DrawTextW(d->hDC,x.c_str(),-1,&o,DT_CENTER|DT_VCENTER|DT_SINGLELINE); r.right-=32; }
        DrawTextW(d->hDC,it.title.c_str(),-1,&r,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        return TRUE; }
    }
    return DefWindowProcW(w,m,wp,lp);
}
static void ShowHistory(){
    if(g_confirm) return;
    HWND fg=GetForegroundWindow();
    if(g_stay&&IsWindowVisible(g_win)){ // already pinned open: bring it forward without resetting the search
        Track(fg); Place(); SetWindowPos(g_win,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
        SetForegroundWindow(g_win); SetFocus(g_edit); return;
    }
    if(fg!=g_win&&fg!=g_mini) g_target=fg;
    ShowWindow(g_mini,SW_HIDE);
    SetWindowTextW(g_edit,L""); g_filter=0; SendMessageW(g_drop,CB_SETCURSEL,0,0);
    Reload(); Place(); SetWindowPos(g_win,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    SetForegroundWindow(g_win); SetFocus(g_edit);
    if(g_auto) ShowPreview(Sel());
}
static LRESULT CALLBACK Hook(int code,WPARAM wp,LPARAM lp){
    KBDLLHOOKSTRUCT* k=(KBDLLHOOKSTRUCT*)lp; DWORD vk=code==HC_ACTION?k->vkCode:0;
    if(code!=HC_ACTION||(wp!=WM_KEYDOWN&&wp!=WM_SYSKEYDOWN)||(k->flags&LLKHF_INJECTED)
       ||(vk>=VK_LSHIFT&&vk<=VK_RMENU)||vk==VK_LWIN||vk==VK_RWIN)
        return CallNextHookEx(NULL,code,wp,lp);
    BYTE m=(GetAsyncKeyState(VK_SHIFT)<0?1:0)|(GetAsyncKeyState(VK_CONTROL)<0?2:0)|((k->flags&LLKHF_ALTDOWN)?4:0)
          |((GetAsyncKeyState(VK_LWIN)<0||GetAsyncKeyState(VK_RWIN)<0)?8:0);
    WORD key=MAKEWORD(vk,m);
    HWND cap=g_cap;
    if(cap&&GetForegroundWindow()==GetParent(cap)){
        if((m&14)||(!m&&vk==VK_BACK)){ PostMessageW(cap,WM_APP+5,key,0); return 1; }
        return CallNextHookEx(NULL,code,wp,lp); // Tab, Esc, Enter keep working
    }
    if(g_rep&&key==MAKEWORD('V',8)){ PostMessageW(g_main,WM_APP+6,0,0); return 1; } // wins over the main window
    if(key==g_key[0]){ PostMessageW(g_main,WM_APP+2,0,0); return 1; }
    if(key==g_key[1]||key==g_key[2]){ PostMessageW(g_main,WM_APP+3,key==g_key[1]?1:(WPARAM)-1,0); return 1; }
    if(g_surf&&vk==VK_ESCAPE){ PostMessageW(g_main,WM_APP+4,0,0); return 1; }
    return CallNextHookEx(NULL,code,wp,lp);
}
static DWORD WINAPI HookThread(LPVOID hi){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
    SetWindowsHookExW(WH_KEYBOARD_LL,Hook,(HINSTANCE)hi,0);
    MSG m; while(GetMessageW(&m,NULL,0,0)>0){}
    return 0;
}
static void InitUI(HINSTANCE hi,HWND main){
    g_main=main;
    g_auto=GetPrivateProfileIntW(L"Settings",L"Preview",1,(g_dir+L"\\settings.ini").c_str())!=0;
    WNDCLASSW wc={}; wc.lpfnWndProc=WinProc; wc.hInstance=hi; wc.lpszClassName=L"ClipboardManagerHistory";
    wc.hCursor=LoadCursor(NULL,IDC_ARROW); wc.hIcon=LoadIconW(hi,MAKEINTRESOURCEW(1)); RegisterClassW(&wc);
    g_win=CreateWindowExW(0,wc.lpszClassName,L"Clipboard Manager",WS_OVERLAPPEDWINDOW,0,0,380,520,NULL,NULL,hi,NULL);
    g_list=CreateWindowW(L"LISTBOX",NULL,WS_CHILD|WS_VISIBLE|LBS_NODATA|LBS_OWNERDRAWFIXED|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,0,0,0,0,g_win,NULL,hi,NULL);
    NONCLIENTMETRICSW nm={}; nm.cbSize=sizeof nm; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS,sizeof nm,&nm,0);
    g_font=CreateFontIndirectW(&nm.lfMessageFont); SendMessageW(g_list,WM_SETFONT,(WPARAM)g_font,0);
    g_edit=CreateWindowExW(0,L"EDIT",NULL,WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,0,0,g_win,NULL,hi,NULL);
    SendMessageW(g_edit,WM_SETFONT,(WPARAM)g_font,0);
    SendMessageW(g_edit,0x1501 /*EM_SETCUEBANNER*/,TRUE,(LPARAM)L"Search");
    g_oldEdit=(WNDPROC)SetWindowLongPtrW(g_edit,GWLP_WNDPROC,(LONG_PTR)EditProc);
    g_status=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_CENTERIMAGE|SS_NOPREFIX,0,0,0,0,g_win,NULL,hi,NULL);
    g_saved=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_RIGHT|SS_CENTERIMAGE|SS_NOPREFIX,0,0,0,0,g_win,NULL,hi,NULL);
    LOGFONTW sf=nm.lfMessageFont; // status bar: normal weight, 1 point larger
    HDC sdc=GetDC(NULL); sf.lfHeight-=MulDiv(1,GetDeviceCaps(sdc,LOGPIXELSY),72); ReleaseDC(NULL,sdc);
    sf.lfWeight=FW_NORMAL; g_sfont=CreateFontIndirectW(&sf);
    SendMessageW(g_status,WM_SETFONT,(WPARAM)g_sfont,0); SendMessageW(g_saved,WM_SETFONT,(WPARAM)g_sfont,0);
    g_drop=CreateWindowW(L"COMBOBOX",NULL,WS_CHILD|WS_VISIBLE|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,0,0,86,200,g_win,(HMENU)(INT_PTR)100,hi,NULL);
    SendMessageW(g_drop,WM_SETFONT,(WPARAM)g_font,0);
    for(const wchar_t* f:FILTERS) SendMessageW(g_drop,CB_ADDSTRING,0,(LPARAM)f);
    SendMessageW(g_drop,CB_SETITEMHEIGHT,(WPARAM)-1,18); SendMessageW(g_drop,CB_SETITEMHEIGHT,0,22);
    SendMessageW(g_drop,CB_SETCURSEL,0,0);
    g_oldDrop=(WNDPROC)SetWindowLongPtrW(g_drop,GWLP_WNDPROC,(LONG_PTR)DropProc);
    COMBOBOXINFO ci={sizeof ci};
    if(GetComboBoxInfo(g_drop,&ci)) g_oldDropList=(WNDPROC)SetWindowLongPtrW(ci.hwndList,GWLP_WNDPROC,(LONG_PTR)DropListProc);
    WNDCLASSW pc={}; pc.lpfnWndProc=PrevProc; pc.hInstance=hi; pc.lpszClassName=L"ClipboardManagerPreview";
    pc.hCursor=LoadCursor(NULL,IDC_ARROW); RegisterClassW(&pc);
    g_prev=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,pc.lpszClassName,L"Preview",WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME,0,0,460,520,g_win,NULL,hi,NULL);
    g_pedit=CreateWindowW(L"EDIT",NULL,WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,0,0,0,0,g_prev,NULL,hi,NULL);
    SendMessageW(g_pedit,WM_SETFONT,(WPARAM)g_font,0); SendMessageW(g_pedit,EM_SETLIMITTEXT,500000,0);
    g_oldP=(WNDPROC)SetWindowLongPtrW(g_pedit,GWLP_WNDPROC,(LONG_PTR)PrevEdit);
    RECT pr; GetClientRect(g_prev,&pr); MoveWindow(g_pedit,0,TH,pr.right,pr.bottom-TH,FALSE);
    InitCommonControls(); // registers the tooltip class
    g_tip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,NULL,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,g_prev,NULL,hi,NULL);
    TOOLINFOW ti={}; ti.cbSize=TTTOOLINFOW_V1_SIZE; ti.uFlags=TTF_SUBCLASS; ti.hwnd=g_prev; ti.uId=1; ti.rect=CloseRect(g_prev); ti.lpszText=(LPWSTR)L"Close";
    SendMessageW(g_tip,TTM_ADDTOOLW,0,(LPARAM)&ti);
    WNDCLASSW bc={}; bc.lpfnWndProc=DefWindowProcW; bc.hInstance=hi; bc.lpszClassName=L"ClipboardManagerBorder";
    bc.hbrBackground=CreateSolidBrush(RGB(100,100,100)); RegisterClassW(&bc);
    for(int i=0;i<2;i++){
        HWND b=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,bc.lpszClassName,NULL,WS_POPUP,0,0,0,0,i?g_prev:g_win,NULL,hi,NULL);
        SetLayeredWindowAttributes(b,0,255,LWA_ALPHA); (i?g_bprev:g_bwin)=b;
    }
    g_oldList=(WNDPROC)SetWindowLongPtrW(g_list,GWLP_WNDPROC,(LONG_PTR)ListProc);
    g_lbar=NewThinBar(g_win,&g_lthin,0,0,0,0);
    // WM_SIZE arrived before the child controls existed, so lay them out now
    RECT wr; GetClientRect(g_win,&wr); SendMessageW(g_win,WM_SIZE,0,MAKELPARAM(wr.right,wr.bottom));
    CloseHandle(CreateThread(NULL,65536,HookThread,hi,STACK_SIZE_PARAM_IS_A_RESERVATION,NULL));
}
