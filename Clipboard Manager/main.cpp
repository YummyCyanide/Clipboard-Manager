// Clipboard Manager - Stage 1: capture + store + tray
#include <windows.h>
#include <objidl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <commdlg.h>
#include <string>
#include <vector>
#include <algorithm>

enum { K_TEXT=1, K_IMAGE=2, K_FILES=3, K_RICH=4 };
enum { P_TEXT=1, P_HTML=2, P_RTF=3, P_FILES=4, P_PNG=5 };
enum { WM_TRAY=WM_APP+1, ID_OPEN=1, ID_PAUSE, ID_EXIT, ID_PREVIEW, ID_SETTINGS, ID_ABOUT, ID_TRACK, ID_LIGHT, ID_DARK, ID_SYSTEM };
typedef std::vector<BYTE> Bytes;

static std::wstring g_dir;
static bool g_paused=false;
static UINT fHtml,fRtf,fPng,fExclude,fHistory,msgTaskbar;
static NOTIFYICONDATAW g_nid;

static Bytes Get(UINT f){
    Bytes b; HANDLE h=GetClipboardData(f); if(!h) return b;
    SIZE_T n=GlobalSize(h); if(!n || n>64u*1024*1024) return b;
    BYTE* p=(BYTE*)GlobalLock(h); if(!p) return b;
    b.assign(p,p+n); GlobalUnlock(h); return b;
}
static unsigned long long Hash(const Bytes& b){
    unsigned long long h=1469598103934665603ULL;
    for(BYTE c:b){ h^=c; h*=1099511628211ULL; }
    return h;
}
static ULONG_PTR g_gdi=0;
static void Gdi(){ if(!g_gdi){ Gdiplus::GdiplusStartupInput gi; Gdiplus::GdiplusStartup(&g_gdi,&gi,NULL); } }
static bool PngFromDib(const Bytes& d,Bytes& out){
    if(d.size()<sizeof(BITMAPINFOHEADER)) return false;
    const BITMAPINFOHEADER* bi=(const BITMAPINFOHEADER*)d.data();
    DWORD colors=bi->biClrUsed?bi->biClrUsed:(bi->biBitCount<=8?1u<<bi->biBitCount:0);
    DWORD off=bi->biSize+colors*4+((bi->biSize==40&&bi->biCompression==BI_BITFIELDS)?12:0);
    BITMAPFILEHEADER fh={0x4D42,(DWORD)(14+d.size()),0,0,14+off};
    Bytes bmp((BYTE*)&fh,(BYTE*)&fh+14); bmp.insert(bmp.end(),d.begin(),d.end());
    IStream* in=SHCreateMemStream(bmp.data(),(UINT)bmp.size());
    IStream* os=SHCreateMemStream(NULL,0);
    bool ok=false; Gdi();
    if(in&&os){
        Gdiplus::Bitmap img(in);
        CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
        if(img.GetLastStatus()==Gdiplus::Ok && img.Save(os,&png,NULL)==Gdiplus::Ok){
            STATSTG st; LARGE_INTEGER z={}; ULONG got=0;
            os->Stat(&st,STATFLAG_NONAME); os->Seek(z,STREAM_SEEK_SET,NULL);
            out.resize(st.cbSize.LowPart);
            ok=SUCCEEDED(os->Read(out.data(),(ULONG)out.size(),&got))&&got==out.size();
        }
    }
    if(in) in->Release(); if(os) os->Release();
    return ok;
}
static void Put(Bytes& f,DWORD v){ f.insert(f.end(),(BYTE*)&v,(BYTE*)&v+4); }
static void Part(Bytes& f,DWORD tag,const Bytes& d){
    if(d.empty()) return; Put(f,tag); Put(f,(DWORD)d.size()); f.insert(f.end(),d.begin(),d.end());
}
static void Tip(const std::wstring& s){
    lstrcpynW(g_nid.szTip,s.c_str(),128); Shell_NotifyIconW(NIM_MODIFY,&g_nid);
}
// grey copy of the tray icon with a red pause badge, built from the normal one
static HICON PausedIcon(HICON src){
    ICONINFO ii={}; if(!GetIconInfo(src,&ii)) return NULL;
    HICON out=NULL; BITMAP bm={};
    if(ii.hbmColor&&GetObjectW(ii.hbmColor,sizeof bm,&bm)){
        int w=bm.bmWidth,h=bm.bmHeight;
        BITMAPINFO bi={}; bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB,0,0,0,0,0};
        std::vector<DWORD> px(w*h),mask(w*h);
        HDC dc=GetDC(NULL);
        GetDIBits(dc,ii.hbmColor,0,h,px.data(),&bi,DIB_RGB_COLORS);
        GetDIBits(dc,ii.hbmMask,0,h,mask.data(),&bi,DIB_RGB_COLORS);
        bool alpha=false; for(DWORD c:px) if(c>>24) alpha=true;
        int d=w*5/8,x0=w-d,y0=h-d; // badge: bottom-right corner
        for(int y=0;y<h;y++) for(int x=0;x<w;x++){
            DWORD& c=px[y*w+x];
            DWORD a=alpha?c>>24:((mask[y*w+x]&0xFFFFFF)?0:255);
            DWORD g=(((c>>16)&255)*30+((c>>8)&255)*59+(c&255)*11)/100;
            c=(a<<24)|g*0x010101;
            int dx=2*(x-x0)+1-d,dy=2*(y-y0)+1-d;
            if(x>=x0&&y>=y0&&dx*dx+dy*dy<=d*d){
                int u=(x-x0)*8/d,v=(y-y0)*8/d; // two white bars on an 8x8 grid
                c=(v>=2&&v<6&&(u==2||u==5))?0xFFFFFFFF:0xFFE81123;
            }
        }
        SetDIBits(dc,ii.hbmColor,0,h,px.data(),&bi,DIB_RGB_COLORS);
        std::vector<BYTE> zero(((w+15)/16)*2*h,0);
        HBITMAP m=CreateBitmap(w,h,1,1,zero.data());
        ReleaseDC(NULL,dc);
        ICONINFO n={TRUE,0,0,m,ii.hbmColor}; out=CreateIconIndirect(&n);
        DeleteObject(m);
    }
    if(ii.hbmColor) DeleteObject(ii.hbmColor); if(ii.hbmMask) DeleteObject(ii.hbmMask);
    return out;
}
static HICON g_icoOn,g_icoOff;
static void SetPaused(bool p){
    g_paused=p; g_nid.hIcon=p&&g_icoOff?g_icoOff:g_icoOn;
    Tip(p?L"Clipboard Manager - tracking paused":L"Clipboard Manager - tracking");
}
// File layout: "CLP1", kind, flags, titleChars, title(UTF-16), {tag,size,data}...
#include "store.h"
#include "sens.h"
#include "ui.h"
#include "mini.h"
#include "set.h"
#include "surf.h"
#include "export.h"
static void SensPurge(){
    KillTimer(g_main,7);
    if(g_sens.empty()) return;
    ULONGLONG now=Now();
    GUITHREADINFO gi={sizeof gi};
    bool busy=g_surf||g_multi||g_confirm||g_pick||(GetGUIThreadInfo(GetCurrentThreadId(),&gi)&&(gi.flags&GUI_INMENUMODE));
    bool gone=false;
    if(!busy) for(size_t i=0;i<g_sens.size();){
        if(g_sens[i].until>now){ i++; continue; }
        bool ok=true; std::vector<ULONGLONG> ids(1,g_sens[i].id);
        for(int g=0;g<=G_PIN;g++) if(Exists(g,ids[0])){ if(Remove(g,ids)) gone=true; else ok=false; }
        if(ok){ g_sens.erase(g_sens.begin()+i); SensWrite(); } else i++; // file busy: try again
    }
    if(gone){
        if(IsWindowVisible(g_win)){ int v=Sel(); Scan(); Apply(v); } else Scan();
        if(IsWindowVisible(g_mini)) MiniReload();
    }
    if(g_sens.empty()) return;
    // checked at least every 30 seconds, because timers pause while the PC sleeps
    ULONGLONG wait=30000;
    for(auto& s:g_sens) wait=std::min<ULONGLONG>(wait,s.until>now?(s.until-now)/10000+1:5000);
    SetTimer(g_main,7,(UINT)wait,NULL);
}
static void Capture(HWND w){
    if(g_paused||GetClipboardSequenceNumber()==g_skipSeq) return;
    if(IsClipboardFormatAvailable(fExclude)) return;
    if(!OpenClipboard(w)){ SetTimer(w,1,100,NULL); return; }
    Bytes no=Get(fHistory);
    if(no.size()>=4 && *(DWORD*)no.data()==0){ CloseClipboard(); return; }
    Bytes text,html,rtf,files,dib,png; std::wstring title; DWORD kind=0;
    if(IsClipboardFormatAvailable(CF_HDROP)){
        HDROP h=(HDROP)GetClipboardData(CF_HDROP);
        if(h){
            UINT n=DragQueryFileW(h,0xFFFFFFFF,NULL,0); wchar_t p[MAX_PATH]=L"";
            if(n) DragQueryFileW(h,0,p,MAX_PATH);
            title=PathFindFileNameW(p); if(n>1) title+=L" (+"+std::to_wstring(n-1)+L")";
            files=Get(CF_HDROP); if(!files.empty()) kind=K_FILES;
        }
    }
    if(!kind){
        text=Get(CF_UNICODETEXT);
        if(text.size()>=2){
            const wchar_t* s=(const wchar_t*)text.data();
            size_t len=wcsnlen(s,text.size()/2);
            for(size_t i=0;i<len&&title.size()<120;i++){
                wchar_t c=s[i]; if(c<32) c=L' ';
                if(c!=L' '||(!title.empty()&&title.back()!=L' ')) title+=c;
            }
            text.resize(len*2); if(!title.empty()) kind=K_TEXT;
        }
        html=Get(fHtml); rtf=Get(fRtf);
        if(kind==K_TEXT&&(!html.empty()||!rtf.empty())) kind=K_RICH;
        if(!kind){
            png=Get(fPng); if(png.empty()) dib=Get(CF_DIB);
            if(!png.empty()||!dib.empty()){ kind=K_IMAGE; title=L"Image"; }
        }
    }
    CloseClipboard();
    if(!kind) return;
    const Bytes& main=kind==K_FILES?files:kind==K_IMAGE?(png.empty()?dib:png):text;
    ULONGLONG id=Hash(main); int grp=GroupOf(kind);
    if(Exists(grp,id)) Touch(grp,id); // duplicate: just move to top
    else {
        if(kind==K_IMAGE&&png.empty()&&!PngFromDib(dib,png)) return;
        Bytes f={'C','L','P','1'};
        Put(f,kind); Put(f,0); Put(f,(DWORD)title.size());
        f.insert(f.end(),(const BYTE*)title.data(),(const BYTE*)(title.data()+title.size()));
        Part(f,P_TEXT,text); Part(f,P_HTML,html); Part(f,P_RTF,rtf); Part(f,P_FILES,files); Part(f,P_PNG,png);
        if(!Append(grp,id,Now(),f)){ Tip(L"Clipboard Manager - save failed"); return; }
        SensSet(id,false); // a deleted clip copied again starts as a normal one
    }
    if(g_max>0) Trim(g_max,std::max(1,g_max/20));
    if(grp==G_IMAGE&&g_maximg>0) Trim(g_maximg,std::max(1,g_maximg/20),G_IMAGE);
    Tip(L"Saved: "+title.substr(0,80));
    g_last=0; if(g_surf) EndSurf(); if(IsWindowVisible(g_win)) Reload();
    if(IsWindowVisible(g_mini)) MiniReload();
}
// About guide: a thin line scroll bar in place of the wide Windows one
static HWND g_guide,g_thin;
static WNDPROC g_oldGuide;
static int g_line=16,g_rows=1,g_wheel=0,g_grab=-1,g_top=0; // line height, visible lines, drag offset inside the thumb
static bool g_over=false;
static int TopLine(){ return (int)CallWindowProcW(g_oldGuide,g_guide,EM_GETFIRSTVISIBLELINE,0,0); } // not SendMessage: GuideProc calls this, so it would call itself forever
static int MaxTop(){ return std::max(0,(int)SendMessageW(g_guide,EM_GETLINECOUNT,0,0)-g_rows); }
static void ScrollGuide(int top){ SendMessageW(g_guide,EM_LINESCROLL,0,std::max(0,std::min(top,MaxTop()))-TopLine()); }
static RECT Thumb(){
    RECT c; GetClientRect(g_thin,&c); int max=MaxTop(); if(!max){ SetRectEmpty(&c); return c; }
    int h=std::max(Px(28),MulDiv(c.bottom,g_rows,max+g_rows)),y=MulDiv(c.bottom-h,std::min(TopLine(),max),max);
    RECT t={0,y,c.right,y+h}; return t;
}
static LRESULT CALLBACK ThinProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    int y=(short)HIWORD(lp);
    switch(m){
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps; HDC dc=BeginPaint(w,&ps); RECT c; GetClientRect(w,&c); FillRect(dc,&c,g_brush);
        RECT t=Thumb();
        if(!IsRectEmpty(&t)){
            bool hot=g_over||g_grab>=0; int wd=Px(hot?5:3); t.left=(c.right-wd)/2; t.right=t.left+wd;
            HBRUSH br=CreateSolidBrush(g_dark?(hot?RGB(170,170,170):RGB(115,115,115)):(hot?RGB(110,110,110):RGB(165,165,165)));
            HGDIOBJ ob=SelectObject(dc,br),op=SelectObject(dc,GetStockObject(NULL_PEN));
            RoundRect(dc,t.left,t.top,t.right+1,t.bottom+1,wd,wd);
            SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(br);
        }
        EndPaint(w,&ps); return 0; }
    case WM_LBUTTONDOWN:{
        RECT t=Thumb(); if(IsRectEmpty(&t)) return 0;
        if(y<t.top) ScrollGuide(TopLine()-g_rows);
        else if(y>=t.bottom) ScrollGuide(TopLine()+g_rows);
        else { g_grab=y-t.top; SetCapture(w); InvalidateRect(w,NULL,FALSE); }
        return 0; }
    case WM_MOUSEMOVE:
        if(!g_over){ g_over=true; TRACKMOUSEEVENT e={sizeof e,TME_LEAVE,w,0}; TrackMouseEvent(&e); InvalidateRect(w,NULL,FALSE); }
        if(g_grab>=0){
            RECT c; GetClientRect(w,&c); RECT t=Thumb(); int room=c.bottom-(t.bottom-t.top);
            if(room>0) ScrollGuide(MulDiv(std::max(0,std::min(y-g_grab,room)),MaxTop(),room));
        }
        return 0;
    case WM_MOUSELEAVE: g_over=false; InvalidateRect(w,NULL,FALSE); return 0;
    case WM_LBUTTONUP: if(g_grab>=0) ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: g_grab=-1; InvalidateRect(w,NULL,FALSE); return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
static LRESULT CALLBACK GuideProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    LRESULT res=0;
    if(m==WM_MOUSEWHEEL){ // an edit box without its own scroll bar ignores the wheel
        UINT n=3; SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&n,0);
        g_wheel+=GET_WHEEL_DELTA_WPARAM(wp)*(n==WHEEL_PAGESCROLL?g_rows:(int)n);
        int lines=g_wheel/WHEEL_DELTA; g_wheel-=lines*WHEEL_DELTA;
        if(lines) ScrollGuide(TopLine()-lines);
    } else res=CallWindowProcW(g_oldGuide,w,m,wp,lp);
    if(g_thin&&TopLine()!=g_top){ g_top=TopLine(); InvalidateRect(g_thin,NULL,FALSE); } // keys, wheel and drag selecting
    return res;
}
static LRESULT CALLBACK AboutProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_COMMAND){ if(HIWORD(wp)==0&&(LOWORD(wp)==IDOK||LOWORD(wp)==IDCANCEL)) DestroyWindow(w); return 0; }
    if(m==WM_CLOSE){ DestroyWindow(w); return 0; }
    if(m==WM_DESTROY){ g_about=g_guide=g_thin=NULL; return 0; }
    if(m==WM_MOUSEWHEEL&&g_guide) return SendMessageW(g_guide,m,wp,lp);
    if(m==WM_CTLCOLORSTATIC) return Colors(wp);
    if(m==WM_ERASEBKGND){ RECT r; GetClientRect(w,&r); FillRect((HDC)wp,&r,g_brush);
        if(g_dark){ // light outline on the left, right and bottom
            HBRUSH br=CreateSolidBrush(RGB(100,100,100));
            RECT side[3]={{0,0,1,r.bottom},{r.right-1,0,r.right,r.bottom},{0,r.bottom-1,r.right,r.bottom}};
            for(RECT& e:side) FillRect((HDC)wp,&e,br);
            DeleteObject(br); }
        RECT box={Px(16),Px(88),Px(414),Px(388)}; // frame around the guide and its scroll line
        HBRUSH line=CreateSolidBrush(Line()); FrameRect((HDC)wp,&box,line); DeleteObject(line);
        return 1; }
    return DefWindowProcW(w,m,wp,lp);
}
// icon and description on top, the guide below it in a box with its own scroll bar
static void ShowAbout(){
    if(g_about){ SetForegroundWindow(g_about); return; } // one About box at a time
    HINSTANCE hi=GetModuleHandleW(NULL);
    WNDCLASSW c={}; c.lpfnWndProc=AboutProc; c.hInstance=hi; c.lpszClassName=L"ClipboardManagerAbout";
    c.hCursor=LoadCursor(NULL,IDC_ARROW); c.hIcon=g_icoOn; RegisterClassW(&c);
    RECT r={0,0,Px(430),Px(414)}; DWORD st=WS_POPUP|WS_CAPTION|WS_SYSMENU; AdjustWindowRect(&r,st,FALSE);
    int wd=r.right-r.left,ht=r.bottom-r.top;
    g_about=CreateWindowExW(WS_EX_TOPMOST,c.lpszClassName,L"About Clipboard Manager",st,(GetSystemMetrics(SM_CXSCREEN)-wd)/2,
        (GetSystemMetrics(SM_CYSCREEN)-ht)/2,wd,ht,NULL,NULL,hi,NULL);
    bool taken=g_rep&&g_key[0]==MAKEWORD('V',8); // Win+V then opens the small window
    std::wstring t=
        L"Main window\n"
        L"\u2022 Open: "+(taken?std::wstring(L"click the tray icon"):Describe(g_key[0])+L", or click the tray icon")+L"\n"
        L"\u2022 Find: type to search; Tab changes the filter\n"
        L"\u2022 Paste: Enter or double-click (Shift+Enter: plain text). Copy only: Ctrl+C or middle-click\n"
        L"\u2022 Select several: Ctrl+click, Shift+click or Ctrl+A\n"
        L"\u2022 Pin / Unpin: Ctrl+B.  Delete: Del.  More: right-click\n"
        L"\u2022 Quick paste older / newer: hold "+Describe(g_key[1])+L" or "+Describe(g_key[2])+L", release to paste, Esc cancels\n"
        L"\u2022 Settings > Option chooses which clips Quick paste goes through\n"
        L"\u2022 Preview turned off? Hold Space to peek (temporary previews have no title bar)\n\n"
        L"Sensitive clips (right-click > Sensitive)\n"
        L"\u2022 For passwords and other private text: the clip is deleted automatically after 30 minutes, the top copy too\n"
        L"\u2022 Not available for pinned clips; pinning a clip keeps it for good\n\n"
        L"Save clips to files (right-click > Save)\n"
        L"\u2022 Text, link, code: RTF (keeps basic formatting) or plain TXT; several go into one file, 3 lines apart"
        L"\n\u2022 Images: PNG or JPG; several are numbered (1), (2)..., with progress and a result report\n"
        L"\u2022 Remembers the last folder. Copied files and folders are not exported\n\n"
        L"Simple Win + V window (turn on in Settings)\n"
        L"\u2022 Shows clips from the last 24, 48 or 72 hours\n"
        L"\u2022 Three dots: Paste, Copy, Delete, Pin / Unpin, Save, Keep on top / Remove from top\n"
        L"\u2022 The 3 latest clips kept on top are shown first. Drag the title bar to move, an edge or corner to resize\n\n"
        L"Settings and tray menu\n"
        L"\u2022 Auto delete old clips or images (checked every 12 hours; pinned clips and copies kept on top are not deleted)\n"
        L"\u2022 Backup (Export, Import) and Delete: choose which list to back up or remove\n"
        L"\u2022 Theme: Light, Dark or System.  Close asks before closing\n\n"
        L"Made by \"Sherlock Holmes\"";
    std::wstring lines; for(wchar_t ch:t){ if(ch==L'\n') lines+=L'\r'; lines+=ch; } // edit boxes need CR LF
    HWND icon=Ctl(g_about,L"STATIC",L"",SS_ICON|SS_REALSIZEIMAGE,16,16,48,48,0);
    SendMessageW(icon,STM_SETICON,(WPARAM)LoadImageW(hi,MAKEINTRESOURCEW(1),IMAGE_ICON,Px(48),Px(48),LR_SHARED),0);
    Ctl(g_about,L"STATIC",L"Clipboard Manager  2.3.8\nKeeps a history of the text, images and files you copy, saved on this PC, so you can use them again.",
        SS_NOPREFIX,80,16,334,64,0);
    g_guide=Ctl(g_about,L"EDIT",lines.c_str(),WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,17,96,386,284,200);
    SendMessageW(g_guide,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(Px(9),Px(4)));
    { HDC dc=GetDC(g_guide); HGDIOBJ o=SelectObject(dc,g_font); TEXTMETRICW tm; GetTextMetricsW(dc,&tm); SelectObject(dc,o); ReleaseDC(g_guide,dc);
      g_line=std::max(1,(int)tm.tmHeight); g_rows=std::max(1,Px(284)/g_line); }
    SetWindowPos(g_guide,NULL,0,0,Px(386),g_rows*g_line,SWP_NOMOVE|SWP_NOZORDER); // whole lines only, none cut in half
    g_oldGuide=(WNDPROC)SetWindowLongPtrW(g_guide,GWLP_WNDPROC,(LONG_PTR)GuideProc);
    WNDCLASSW sc={}; sc.lpfnWndProc=ThinProc; sc.hInstance=hi; sc.lpszClassName=L"ClipboardManagerThin";
    sc.hCursor=LoadCursor(NULL,IDC_ARROW); RegisterClassW(&sc);
    g_top=0; g_wheel=0; g_over=false; g_thin=Ctl(g_about,sc.lpszClassName,L"",0,403,94,9,288,0);
    ApplyTheme(); // dark or light title bar and scroll bar
    ShowWindow(g_about,SW_SHOW); SetForegroundWindow(g_about); SetFocus(g_guide); SendMessageW(g_guide,EM_SETSEL,0,0); HideCaret(g_guide);
}
static LRESULT CALLBACK Proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==msgTaskbar){ Shell_NotifyIconW(NIM_ADD,&g_nid); return 0; }
    switch(m){
    case WM_CLIPBOARDUPDATE: SetTimer(w,1,50,NULL); return 0;
    case WM_TIMER: KillTimer(w,wp); if(wp==1){ Capture(w); if(g_gdi&&!IsWindowVisible(g_win)){ GdiDone(); SetProcessWorkingSetSize(GetCurrentProcess(),(SIZE_T)-1,(SIZE_T)-1); } } else if(wp==2) PasteTick(); else if(wp==3) Restore(); else if(wp==5) NextClip(); else if(wp==6){ // hourly clock check (timers pause in sleep); deletes every 12 hours
        bool busy=g_surf||g_multi||g_confirm||g_pick; if(!busy) AutoDeleteDue(); SetTimer(w,6,busy?60000:3600000,NULL); } else if(wp==7) SensPurge(); else SurfTick(); return 0;
    case WM_APP+3: Key(0xE8,false); Key(0xE8,true); SensPurge(); Surf((int)wp); return 0;
    case WM_APP+4: EndSurf(); return 0;
    case WM_APP+7: if(g_theme==2) ApplyTheme(); return 0; // Windows theme changed
    case WM_APP+6: Key(0xE8,false); Key(0xE8,true); SensPurge(); ShowMini(); return 0;
    case WM_APP+2: Key(0xE8,false); Key(0xE8,true); SensPurge(); ShowHistory(); return 0; // dummy key stops Start menu
    case WM_TRAY:
        if(lp==WM_LBUTTONUP){ SensPurge(); ShowHistory(); }
        if(lp==WM_RBUTTONUP){
            HMENU mn=CreatePopupMenu(); POINT p; GetCursorPos(&p);
            AppendMenuW(mn,MF_STRING,ID_OPEN,L"Data files");
            HMENU tr=CreatePopupMenu(); // destroyed together with mn
            AppendMenuW(tr,MF_STRING,ID_TRACK,L"On");
            AppendMenuW(tr,MF_STRING,ID_PAUSE,L"Off");
            CheckMenuRadioItem(tr,0,1,g_paused?1:0,MF_BYPOSITION);
            AppendMenuW(mn,MF_POPUP,(UINT_PTR)tr,L"Tracking");
            HMENU th=CreatePopupMenu();
            AppendMenuW(th,MF_STRING,ID_LIGHT,L"Light");
            AppendMenuW(th,MF_STRING,ID_DARK,L"Dark");
            AppendMenuW(th,MF_STRING,ID_SYSTEM,L"System");
            CheckMenuRadioItem(th,0,2,g_theme,MF_BYPOSITION);
            AppendMenuW(mn,MF_POPUP,(UINT_PTR)th,L"Theme");
            AppendMenuW(mn,MF_STRING|(g_auto?MF_CHECKED:0),ID_PREVIEW,L"Preview");
            AppendMenuW(mn,MF_STRING,ID_SETTINGS,L"Settings...");
            AppendMenuW(mn,MF_STRING,ID_ABOUT,L"About");
            AppendMenuW(mn,MF_STRING,ID_EXIT,L"Close");
            SetForegroundWindow(w); TrackPopupMenu(mn,0,p.x,p.y,0,w,NULL); DestroyMenu(mn);
        }
        return 0;
    case WM_COMMAND:
        if(LOWORD(wp)==ID_OPEN) ShellExecuteW(NULL,L"open",g_dir.c_str(),NULL,NULL,SW_SHOW);
        if(LOWORD(wp)==ID_TRACK) SetPaused(false);
        if(LOWORD(wp)==ID_PAUSE) SetPaused(true);
        if(LOWORD(wp)==ID_PREVIEW){ g_auto=!g_auto; WritePrivateProfileStringW(L"Settings",L"Preview",g_auto?L"1":L"0",(g_dir+L"\\settings.ini").c_str()); }
        if(LOWORD(wp)==ID_SETTINGS) ShowSettings();
        if(LOWORD(wp)==ID_ABOUT) ShowAbout();
        if(LOWORD(wp)>=ID_LIGHT&&LOWORD(wp)<=ID_SYSTEM) SetTheme(LOWORD(wp)-ID_LIGHT);
        if(LOWORD(wp)==ID_EXIT&&ConfirmExit()) DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        RemoveClipboardFormatListener(w); Shell_NotifyIconW(NIM_DELETE,&g_nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w,m,wp,lp);
}
int WINAPI wWinMain(HINSTANCE hi,HINSTANCE,LPWSTR,int){
    CreateMutexW(NULL,TRUE,L"ClipboardManager_Single");
    if(GetLastError()==ERROR_ALREADY_EXISTS) return 0;
    wchar_t ap[MAX_PATH];
    if(FAILED(SHGetFolderPathW(NULL,CSIDL_APPDATA,NULL,0,ap))) return 1;
    g_dir=std::wstring(ap)+L"\\Clipboard Manager";
    CreateDirectoryW(g_dir.c_str(),NULL);
    Migrate();
    fHtml=RegisterClipboardFormatW(L"HTML Format");
    fRtf=RegisterClipboardFormatW(L"Rich Text Format");
    fPng=RegisterClipboardFormatW(L"PNG");
    fExclude=RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    fHistory=RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    msgTaskbar=RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc={}; wc.lpfnWndProc=Proc; wc.hInstance=hi; wc.lpszClassName=L"ClipboardManagerWnd";
    RegisterClassW(&wc);
    HWND w=CreateWindowW(wc.lpszClassName,L"Clipboard Manager",0,0,0,0,0,NULL,NULL,hi,NULL);
    g_nid.cbSize=sizeof g_nid; g_nid.hWnd=w; g_nid.uID=1;
    g_nid.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP; g_nid.uCallbackMessage=WM_TRAY;
    g_nid.hIcon=(HICON)LoadImageW(hi,MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),0);
    g_icoOn=g_nid.hIcon; g_icoOff=PausedIcon(g_icoOn);
    lstrcpyW(g_nid.szTip,L"Clipboard Manager");
    Shell_NotifyIconW(NIM_ADD,&g_nid);
    InitUI(hi,w);
    InitMini(hi);
    LoadConfig();
    AutoDeleteDue(); SetTimer(w,6,3600000,NULL);
    AddClipboardFormatListener(w);
    SensLoad(); SensPurge(); // deadlines that passed while the app was closed
    Scan(); // index once, so the first open is instant
    SetProcessWorkingSetSize(GetCurrentProcess(),(SIZE_T)-1,(SIZE_T)-1);
    MSG msg; while(GetMessageW(&msg,NULL,0,0)>0){ HWND dlg=g_pick?g_pick:g_set; if(dlg&&IsDialogMessageW(dlg,&msg)) continue; if(g_about&&IsDialogMessageW(g_about,&msg)) continue; TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
