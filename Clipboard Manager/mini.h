// Simple Win+V window ("Replace Windows Default Clipboard"): recent clips as cards, with its own pins
static const ULONGLONG HOUR=36000000000ULL;
static int g_hours=24;
static std::vector<Item> g_ml;    // clips on screen (own copies)
static int g_msel=0,g_mscroll=0;
static const int MWMIN=275,MHEAD=32,MCARD=72,MSTEP=80,MPAD=12,MFOOT=30;
static int MW=340,MH=454; // adjustable, remembered in settings.ini
#define MVIEW (MH-MHEAD-MFOOT)
static const int MHMIN=MHEAD+MFOOT+MCARD; // room for at least one card
// Move and resize are done here, not by Windows, so nothing ever snaps
enum { D_MOVE=1, D_LEFT=2, D_RIGHT=4, D_TOP=8, D_BOTTOM=16 };
static int g_drag=0;
static POINT g_dragAt;  // cursor position when the drag began
static RECT g_dragRect; // window rectangle when the drag began
// what a press at this client point would drag (0: nothing, a normal click)
static int DragAt(POINT p){
    int d=0;
    if(p.x<6) d|=D_LEFT; else if(p.x>=MW-6) d|=D_RIGHT;
    if(p.y<5) d|=D_TOP; else if(p.y>=MH-8) d|=D_BOTTOM;
    if(d) return d;
    if((p.y<MHEAD&&p.x<MW-40)||p.y>=MH-MFOOT) return D_MOVE; // title bar or footer
    return 0;
}
static void DragTo(HWND w){
    POINT p; GetCursorPos(&p); int dx=p.x-g_dragAt.x,dy=p.y-g_dragAt.y;
    RECT r=g_dragRect;
    if(g_drag==D_MOVE) OffsetRect(&r,dx,dy);
    if(g_drag&D_LEFT) r.left=std::min<LONG>(r.left+dx,r.right-MWMIN);
    if(g_drag&D_RIGHT) r.right=std::max<LONG>(r.right+dx,r.left+MWMIN);
    if(g_drag&D_TOP) r.top=std::min<LONG>(r.top+dy,r.bottom-MHMIN);
    if(g_drag&D_BOTTOM) r.bottom=std::max<LONG>(r.bottom+dy,r.top+MHMIN);
    SetWindowPos(w,NULL,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
    UpdateWindow(w);
}
static void DragEnd(){
    if(!g_drag) return;
    int was=g_drag; g_drag=0; ReleaseCapture();
    if(was!=D_MOVE){
        WritePrivateProfileStringW(L"Mini",L"W",std::to_wstring(MW).c_str(),IniPath().c_str());
        WritePrivateProfileStringW(L"Mini",L"H",std::to_wstring(MH).c_str(),IniPath().c_str());
    }
}
static HFONT g_mhead=NULL,g_msmall=NULL;
static size_t g_npins=0; // all pins, also those not shown
// pins are full copies in Pinned.clip (no limit); the newest 3 are shown
static std::vector<Item> PinList(){
    std::vector<Item> out; g_npins=0;
    HANDLE h=GOpen(G_PIN,false); if(h==INVALID_HANDLE_VALUE) return out;
    ULONGLONG off=0,end=Len(h); Rec r;
    for(;Next(h,off,end,r);off+=sizeof r+r.size){
        Bytes b(std::min<DWORD>(r.size,1024));
        if(b.size()<16||!RdAt(h,off+sizeof r,b.data(),(DWORD)b.size())||memcmp(b.data(),"CLP1",4)) continue;
        DWORD* d=(DWORD*)b.data(); size_t n=d[3]; if(16+n*2>b.size()) continue;
        Item it; it.grp=G_PIN; it.id=r.id; it.off=off; it.time=r.time; it.kind=d[1]; it.mark=0; it.loaded=false;
        it.title.assign((wchar_t*)(b.data()+16),n); out.push_back(it);
    }
    CloseHandle(h);
    std::sort(out.begin(),out.end(),[](const Item&a,const Item&b){return a.time>b.time;});
    g_npins=out.size();
    if(out.size()>3) out.resize(3);
    return out;
}
// the same clip in the history, if it is still there
static const Item* Original(ULONGLONG id){
    for(auto& it:g_items) if(it.id==id) return &it;
    return NULL;
}
static void FreeThumbs(){ for(auto& t:g_thumbs) delete t.second; g_thumbs.clear(); }
static void MiniClamp(){
    int max=std::max(0,(int)g_ml.size()*MSTEP-(MSTEP-MCARD)-MVIEW);
    g_mscroll=std::max(0,std::min(g_mscroll,max));
}
static void MiniShowSel(){
    int top=g_msel*MSTEP;
    if(top<g_mscroll) g_mscroll=top;
    if(top+MCARD>g_mscroll+MVIEW) g_mscroll=top+MCARD-MVIEW;
    MiniClamp(); InvalidateRect(g_mini,NULL,FALSE);
}
// latest 3 pins first (any age), then everything from the last N hours
static void MiniReload(){
    Scan(); FreeThumbs(); g_ml=PinList(); ULONGLONG now=Now();
    size_t pins=g_ml.size();
    for(auto& p:g_ml){ const Item* o=Original(p.id); p.mark=o?o->mark:0; }
    for(auto& it:g_items){
        bool shown=false; for(size_t i=0;i<pins;i++) if(g_ml[i].id==it.id) shown=true;
        if(!shown&&(it.time>=now||now-it.time<=(ULONGLONG)g_hours*HOUR)) g_ml.push_back(it);
    }
    for(auto& it:g_ml){ std::wstring().swap(it.body); it.loaded=false; }
    g_msel=std::max(0,std::min(g_msel,(int)g_ml.size()-1)); MiniClamp();
    InvalidateRect(g_mini,NULL,FALSE);
}
// small copy of a stored picture, kept only while the window is open
static Gdiplus::Bitmap* Thumb(const Item& it){
    Key2 k(it.grp,it.id);
    for(auto& t:g_thumbs) if(t.first==k) return t.second;
    Gdiplus::Bitmap* out=NULL; Bytes f;
    if(ReadClip(it.grp,it.id,it.off,f,200u*1024*1024)&&f.size()>=16){
        size_t pos=16+(size_t)((DWORD*)f.data())[3]*2;
        while(pos+8<=f.size()){
            DWORD tag,n; memcpy(&tag,&f[pos],4); memcpy(&n,&f[pos+4],4); pos+=8;
            if(n>f.size()-pos) break;
            if(tag==P_PNG){
                IStream* s=SHCreateMemStream(&f[pos],n);
                if(s){
                    Gdi();
                    {
                        Gdiplus::Bitmap img(s);
                        double iw=img.GetWidth(),ih=img.GetHeight();
                        if(iw>0&&ih>0){
                            double z=std::min(1.0,std::min(240.0/iw,56.0/ih));
                            int w=std::max(1,(int)(iw*z)),h=std::max(1,(int)(ih*z));
                            out=new Gdiplus::Bitmap(w,h,PixelFormat32bppPARGB);
                            Gdiplus::Graphics g(out); g.DrawImage(&img,0,0,w,h);
                        }
                    }
                    s->Release();
                }
                break;
            }
            pos+=n;
        }
    }
    g_thumbs.push_back({k,out}); return out;
}
static void Fill(HDC dc,const RECT& r,COLORREF c){ HBRUSH b=CreateSolidBrush(c); FillRect(dc,&r,b); DeleteObject(b); }
static void MiniPaint(HDC dc){
    RECT all={0,0,MW,MH}; Fill(dc,all,g_dark?RGB(32,32,32):RGB(211,218,221));
    SetBkMode(dc,TRANSPARENT);
    HGDIOBJ of=SelectObject(dc,g_font); SetTextColor(dc,FG());
    int saved=SaveDC(dc); IntersectClipRect(dc,0,MHEAD,MW,MH-MFOOT);
    if(g_ml.empty()){ RECT r={MPAD,MHEAD+20,MW-MPAD,MHEAD+60}; DrawTextW(dc,L"Nothing here yet",-1,&r,DT_CENTER|DT_SINGLELINE); }
    for(int i=0;i<(int)g_ml.size();i++){
        int y=MHEAD+i*MSTEP-g_mscroll; if(y+MCARD<MHEAD||y>MH-MFOOT) continue;
        const Item& it=g_ml[i];
        RECT c={MPAD,y,MW-MPAD,y+MCARD}; Fill(dc,c,g_dark?RGB(50,50,50):RGB(255,255,255));
        if(i==g_msel){
            HBRUSH b=CreateSolidBrush(g_dark?RGB(170,180,190):RGB(83,94,104)); RECT f=c;
            FrameRect(dc,&f,b); InflateRect(&f,-1,-1); FrameRect(dc,&f,b); DeleteObject(b);
        }
        Gdiplus::Bitmap* img=it.kind==K_IMAGE?Thumb(it):NULL;
        if(img){
            double iw=img->GetWidth(),ih=img->GetHeight(),z=std::min(1.0,(c.right-c.left-52)/iw);
            Gdiplus::Graphics g(dc); g.DrawImage(img,(int)(c.left+12),y+8,(int)(iw*z),(int)(ih*z));
        }
        else { RECT t={c.left+12,y+10,c.right-44,y+MCARD-10}; DrawTextW(dc,it.title.c_str(),-1,&t,DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS|DT_NOPREFIX); }
        RECT d={c.right-40,y+4,c.right-6,y+24}; DrawTextW(dc,L"\u2022\u2022\u2022",-1,&d,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        std::wstring mark;
        if(it.grp==G_PIN) mark=L"On top";
        if(it.mark) mark+=mark.empty()?L"\u2605":L"  \u2605";
        RECT m={c.right-120,c.bottom-22,c.right-10,c.bottom-4};
        SetTextColor(dc,g_dark?RGB(234,179,8):RGB(161,98,7)); DrawTextW(dc,mark.c_str(),-1,&m,DT_RIGHT|DT_VCENTER|DT_SINGLELINE); SetTextColor(dc,FG());
    }
    int total=(int)g_ml.size()*MSTEP-(MSTEP-MCARD);
    if(total>MVIEW){
        int h=std::max(24,MVIEW*MVIEW/total),y=MHEAD+(MVIEW-h)*g_mscroll/(total-MVIEW);
        RECT s={MW-6,y,MW-3,y+h}; Fill(dc,s,RGB(128,128,128));
    }
    RestoreDC(dc,saved);
    // footer: clips on the left, pins on the right, inset like the cards
    SelectObject(dc,g_msmall); SetTextColor(dc,g_dark?RGB(190,190,190):RGB(65,72,80));
    RECT ft={MPAD+2,MH-MFOOT,MW-MPAD-2,MH};
    std::wstring left=std::to_wstring(g_ml.size())+(g_ml.size()==1?L" clip":L" clips"),right=L"On top "+std::to_wstring(g_npins);
    DrawTextW(dc,left.c_str(),-1,&ft,DT_LEFT|DT_VCENTER|DT_SINGLELINE);
    DrawTextW(dc,right.c_str(),-1,&ft,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
    SetTextColor(dc,FG());
    SelectObject(dc,g_mhead); RECT t={MPAD+4,0,MW-60,MHEAD}; DrawTextW(dc,L"Clipboard",-1,&t,DT_VCENTER|DT_SINGLELINE);
    RECT x={MW-40,0,MW-4,MHEAD}; DrawTextW(dc,L"\u2715",-1,&x,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    HBRUSH b=CreateSolidBrush(g_dark?RGB(100,100,100):RGB(150,150,150)); FrameRect(dc,&all,b); DeleteObject(b);
    SelectObject(dc,of);
}
static void MiniUse(int i,bool paste){
    if(i<0||i>=(int)g_ml.size()||g_confirm) return;
    Item it=g_ml[i];
    if(Send(LoadItem(it,false),paste)&&!paste){
        const Item* o=Original(it.id); if(o) Touch(o->grp,o->id); // never reorders the pins
    }
}
static void MiniDelete(int i){
    if(i<0||i>=(int)g_ml.size()||g_confirm) return;
    Item it=g_ml[i];
    if(g_warn){
        g_confirm=true;
        int a=MessageBoxW(g_mini,L"Permanently delete this clip?",L"Clipboard Manager",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2|MB_TOPMOST);
        g_confirm=false; SetFocus(g_mini);
        if(a!=IDYES) return;
    }
    // Delete here removes the clip from the history and from the pins
    std::vector<ULONGLONG> ids(1,it.id);
    for(int g=0;g<=G_PIN;g++) if(Exists(g,it.id)) Remove(g,ids);
    MiniReload();
}
// Save / Unsave writes the same flag the main window uses
static void MiniSave(int i){
    if(i<0||i>=(int)g_ml.size()) return;
    Item it=g_ml[i]; DWORD mark=it.mark?0:1;
    if(mark) SensSet(it.id,false); // Saved clips are never auto deleted
    const Item* o=Original(it.id);
    if(o){
        HANDLE h=GOpen(o->grp,true); if(h==INVALID_HANDLE_VALUE) return;
        ULONGLONG off=o->off; Rec r;
        if(Find(h,o->id,off,r)) WrAt(h,off+sizeof r+8,&mark,4);
        CloseHandle(h);
    } else { // only the pinned copy is left: put it back into the history as Saved
        Bytes b; if(!ReadClip(G_PIN,it.id,it.off,b,200u*1024*1024)||b.size()<16) return;
        memcpy(&b[8],&mark,4); Append(GroupOf(it.kind),it.id,Now(),b);
    }
    MiniReload();
}
static void MiniPin(int i){
    if(i<0||i>=(int)g_ml.size()) return;
    Item it=g_ml[i];
    if(it.grp==G_PIN) Remove(G_PIN,std::vector<ULONGLONG>(1,it.id));
    else if(Exists(G_PIN,it.id)) Touch(G_PIN,it.id); // pinned before: now the newest
    else {
        Bytes b;
        if(!ReadClip(it.grp,it.id,it.off,b,200u*1024*1024)||!Append(G_PIN,it.id,Now(),b)){
            MessageBoxW(g_mini,L"Could not keep this clip on top.",L"Clipboard Manager",MB_OK|MB_TOPMOST); return;
        }
    }
    MiniReload();
}
static void MiniMenu(int i,POINT p){
    if(i<0||i>=(int)g_ml.size()) return;
    Item it=g_ml[i]; bool pin=it.grp==G_PIN;
    HMENU mn=CreatePopupMenu();
    AppendMenuW(mn,MF_STRING,1,L"Paste");
    AppendMenuW(mn,MF_STRING,2,L"Copy");
    AppendMenuW(mn,MF_STRING,3,L"Delete");
    AppendMenuW(mn,MF_STRING,4,it.mark?L"Unpin":L"Pin");
    if(it.kind!=K_FILES) AppendMenuW(mn,MF_STRING,6,L"Save...");
    bool sens=IsSens(it.id);
    AppendMenuW(mn,MF_STRING|(it.mark?MF_GRAYED:0),7,sens?L"Unsensitive":L"Sensitive (30 min)");
    AppendMenuW(mn,MF_SEPARATOR,0,NULL);
    AppendMenuW(mn,MF_STRING,5,pin?L"Remove from top":L"Keep on top");
    ClientToScreen(g_mini,&p);
    int c=TrackPopupMenu(mn,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,g_mini,NULL); DestroyMenu(mn);
    // a clip captured while the menu was open may have moved the rows
    for(i=0;i<(int)g_ml.size();i++) if(g_ml[i].grp==it.grp&&g_ml[i].id==it.id) break;
    if(c==7){ SensSet(it.id,!sens); SensPurge(); return; }
    if(c==6){ ExportClips(g_mini,std::vector<Item>(1,it)); return; }
    if(c==1) MiniUse(i,true); else if(c==2) MiniUse(i,false); else if(c==3) MiniDelete(i);
    else if(c==4) MiniSave(i); else if(c==5) MiniPin(i);
}
static int MiniHit(int y){
    if(y<MHEAD||y>=MH-MFOOT) return -1;
    int v=y-MHEAD+g_mscroll,i=v/MSTEP;
    return i<(int)g_ml.size()&&v%MSTEP<MCARD?i:-1;
}
static LRESULT CALLBACK MiniProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    switch(m){
    case WM_ERASEBKGND: return 1;
    case WM_SETTINGCHANGE: if(lp&&!lstrcmpW((LPCWSTR)lp,L"ImmersiveColorSet")) PostMessageW(g_main,WM_APP+7,0,0); return 0;
    case WM_SETCURSOR:{
        POINT p; GetCursorPos(&p); ScreenToClient(w,&p); int d=g_drag?g_drag:DragAt(p);
        LPCWSTR c=IDC_ARROW;
        if(d==D_LEFT||d==D_RIGHT) c=IDC_SIZEWE;
        else if(d==D_TOP||d==D_BOTTOM) c=IDC_SIZENS;
        else if(d==(D_LEFT|D_TOP)||d==(D_RIGHT|D_BOTTOM)) c=IDC_SIZENWSE;
        else if(d==(D_RIGHT|D_TOP)||d==(D_LEFT|D_BOTTOM)) c=IDC_SIZENESW;
        SetCursor(LoadCursor(NULL,c)); return TRUE; }
    case WM_LBUTTONDOWN:{
        POINT p={(short)LOWORD(lp),(short)HIWORD(lp)};
        g_drag=DragAt(p);
        if(g_drag){ GetCursorPos(&g_dragAt); GetWindowRect(w,&g_dragRect); SetCapture(w); }
        return 0; }
    case WM_MOUSEMOVE: if(g_drag) DragTo(w); return 0;
    case WM_CAPTURECHANGED: if(g_drag) DragEnd(); return 0;
    case WM_SIZE: MW=LOWORD(lp); MH=HIWORD(lp); MiniClamp(); InvalidateRect(w,NULL,FALSE); return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps; HDC dc=BeginPaint(w,&ps);
        HDC mem=CreateCompatibleDC(dc); HBITMAP bm=CreateCompatibleBitmap(dc,MW,MH); HGDIOBJ old=SelectObject(mem,bm);
        MiniPaint(mem); BitBlt(dc,0,0,MW,MH,mem,0,0,SRCCOPY);
        SelectObject(mem,old); DeleteObject(bm); DeleteDC(mem); EndPaint(w,&ps); return 0; }
    case WM_MOUSEWHEEL: g_mscroll-=GET_WHEEL_DELTA_WPARAM(wp)*MSTEP/WHEEL_DELTA; MiniClamp(); InvalidateRect(w,NULL,FALSE); return 0;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP:{
        POINT p={(short)LOWORD(lp),(short)HIWORD(lp)};
        if(g_drag){ if(m==WM_LBUTTONUP) DragEnd(); return 0; }
        if(m==WM_LBUTTONUP&&p.y<MHEAD&&p.x>=MW-40){ ShowWindow(w,SW_HIDE); SetForegroundWindow(g_target); return 0; }
        int i=MiniHit(p.y); if(i<0) return 0;
        g_msel=i; InvalidateRect(w,NULL,FALSE);
        bool dots=p.x>=MW-MPAD-44&&(p.y-MHEAD+g_mscroll)%MSTEP<28;
        if(m==WM_MBUTTONUP) MiniUse(i,false);
        else if(m==WM_RBUTTONUP||dots) MiniMenu(i,p);
        else MiniUse(i,true);
        return 0; }
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE){ ShowWindow(w,SW_HIDE); SetForegroundWindow(g_target); }
        else if(wp==VK_UP||wp==VK_DOWN){ g_msel=std::max(0,std::min(g_msel+(wp==VK_UP?-1:1),(int)g_ml.size()-1)); MiniShowSel(); }
        else if(wp==VK_RETURN) MiniUse(g_msel,true);
        else if(wp==VK_DELETE) MiniDelete(g_msel);
        else if(wp=='C'&&GetKeyState(VK_CONTROL)<0) MiniUse(g_msel,false);
        return 0;
    case WM_ACTIVATE: // same rule as the main window
        if(LOWORD(wp)==WA_INACTIVE&&!g_confirm){ if(g_stay) SetTimer(w,5,60,NULL); else ShowWindow(w,SW_HIDE); }
        return 0;
    case WM_TIMER: KillTimer(w,wp); Track(GetForegroundWindow()); return 0;
    case WM_CLOSE: ShowWindow(w,SW_HIDE); return 0;
    case WM_SHOWWINDOW:
        if(!wp){ DragEnd(); FreeThumbs(); std::vector<Item>().swap(g_ml); GdiDone(); }
        break;
    }
    return DefWindowProcW(w,m,wp,lp);
}
static void InitMini(HINSTANCE hi){
    WNDCLASSW wc={}; wc.style=CS_DROPSHADOW; wc.lpfnWndProc=MiniProc; wc.hInstance=hi; wc.lpszClassName=L"ClipboardManagerMini";
    wc.hCursor=LoadCursor(NULL,IDC_ARROW); RegisterClassW(&wc);
    g_mini=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,wc.lpszClassName,L"Clipboard",WS_POPUP,0,0,MW,MH,NULL,NULL,hi,NULL);
    LOGFONTW f; GetObjectW(g_font,sizeof f,&f); LOGFONTW small=f; small.lfHeight=f.lfHeight*11/12; g_msmall=CreateFontIndirectW(&small);
    f.lfHeight=f.lfHeight*7/6; g_mhead=CreateFontIndirectW(&f);
}
static void ShowMini(){
    if(g_confirm) return;
    if(IsWindowVisible(g_mini)){ ShowWindow(g_mini,SW_HIDE); SetForegroundWindow(g_target); return; } // Win+V again closes
    HWND fg=GetForegroundWindow(); Track(fg);
    // next to the text cursor when the program reports one, else next to the mouse
    POINT p; GetCursorPos(&p);
    GUITHREADINFO gi={sizeof gi};
    if(fg&&GetGUIThreadInfo(GetWindowThreadProcessId(fg,NULL),&gi)&&gi.hwndCaret){
        POINT c={gi.rcCaret.left,gi.rcCaret.bottom+4}; ClientToScreen(gi.hwndCaret,&c); p=c;
    }
    MONITORINFO mi={sizeof mi}; GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi);
    RECT a=mi.rcWork;
    // saved height, reduced (not overwritten) if this screen is shorter
    MH=std::max(MHMIN,std::min<int>(GetPrivateProfileIntW(L"Mini",L"H",454,IniPath().c_str()),a.bottom-a.top));
    MW=std::max(MWMIN,std::min<int>(GetPrivateProfileIntW(L"Mini",L"W",340,IniPath().c_str()),a.right-a.left));
    int x=std::max<int>(a.left,std::min<int>(p.x,a.right-MW)),y=std::max<int>(a.top,std::min<int>(p.y,a.bottom-MH));
    ShowWindow(g_win,SW_HIDE); g_msel=0; g_mscroll=0; MiniReload();
    SetWindowPos(g_mini,HWND_TOPMOST,x,y,MW,MH,SWP_SHOWWINDOW);
    SetForegroundWindow(g_mini); SetFocus(g_mini);
}
