// Exit confirmation and "Export" (text: rtf/txt, images: png/jpg)
#include <richedit.h>

// ---------- small dialog windows ----------
static int g_dlgAns; // 0 open, 1 yes, 2 no/cancel
static LRESULT CALLBACK DlgProc(HWND w,UINT m,WPARAM wp,LPARAM lp){
    if(m==WM_COMMAND){ g_dlgAns=LOWORD(wp)==IDYES?1:2; return 0; }
    if(m==WM_CLOSE){ g_dlgAns=2; return 0; }
    if(m==WM_CTLCOLORSTATIC) return Colors(wp);
    if(m==WM_ERASEBKGND){ RECT r; GetClientRect(w,&r); FillRect((HDC)wp,&r,g_brush);
        if(g_dark&&GetDlgItem(w,IDNO)){ // Close question: light outline on the left, right and bottom
            HBRUSH br=CreateSolidBrush(RGB(100,100,100));
            RECT side[3]={{0,0,1,r.bottom},{r.right-1,0,r.right,r.bottom},{0,r.bottom-1,r.right,r.bottom}};
            for(RECT& s:side) FillRect((HDC)wp,&s,br);
            DeleteObject(br); }
        return 1; }
    return DefWindowProcW(w,m,wp,lp);
}
static int Px(int v){ HDC d=GetDC(NULL); int dpi=GetDeviceCaps(d,LOGPIXELSX); ReleaseDC(NULL,d); return MulDiv(v,dpi,96); }
static HWND Ctl(HWND p,const wchar_t* cls,const wchar_t* t,DWORD style,int x,int y,int cx,int cy,int id){
    HWND h=CreateWindowExW(0,cls,t,WS_CHILD|WS_VISIBLE|style,Px(x),Px(y),Px(cx),Px(cy),p,(HMENU)(INT_PTR)id,GetModuleHandleW(NULL),NULL);
    SendMessageW(h,WM_SETFONT,(WPARAM)g_font,0); return h;
}
static HWND Dlg(HWND owner,int cx,int cy){ // centred on the screen
    WNDCLASSW c={}; c.lpfnWndProc=DlgProc; c.hInstance=GetModuleHandleW(NULL); c.lpszClassName=L"CmDlg";
    c.hCursor=LoadCursor(NULL,IDC_ARROW); c.hIcon=g_icoOn; RegisterClassW(&c);
    RECT r={0,0,Px(cx),Px(cy)}; DWORD st=WS_POPUP|WS_CAPTION|WS_SYSMENU; AdjustWindowRect(&r,st,FALSE);
    int wd=r.right-r.left,ht=r.bottom-r.top; g_dlgAns=0;
    return CreateWindowExW(WS_EX_TOPMOST,c.lpszClassName,L"Clipboard Manager",st,(GetSystemMetrics(SM_CXSCREEN)-wd)/2,
        (GetSystemMetrics(SM_CYSCREEN)-ht)/2,wd,ht,owner,NULL,c.hInstance,NULL);
}
static void Pump(HWND d){
    MSG m; while(PeekMessageW(&m,NULL,0,0,PM_REMOVE)){
        if(m.message==WM_QUIT){ PostQuitMessage((int)m.wParam); g_dlgAns=2; return; }
        if(!IsDialogMessageW(d,&m)){ TranslateMessage(&m); DispatchMessageW(&m); }
    }
}
static bool ConfirmExit(){
    if(g_confirm) return false;
    g_confirm=true;
    HWND d=Dlg(NULL,340,118);
    Ctl(d,L"STATIC",L"You are about to close Clipboard Manager.\nAre you sure, you want to?",SS_CENTER,10,18,320,44,0);
    Ctl(d,L"BUTTON",L"Yes",WS_TABSTOP,80,76,82,28,IDYES);
    HWND no=Ctl(d,L"BUTTON",L"No",WS_TABSTOP|BS_DEFPUSHBUTTON,178,76,82,28,IDNO);
    ShowWindow(d,SW_SHOW); SetForegroundWindow(d); SetFocus(no);
    while(!g_dlgAns){ WaitMessage(); Pump(d); }
    DestroyWindow(d); g_confirm=false;
    return g_dlgAns==1;
}

// ---------- clip data ----------
static Bytes PartOf(const Item& it,DWORD want){
    Bytes f; if(!ReadClip(it.grp,it.id,it.off,f,200u*1024*1024)||f.size()<16) return Bytes();
    size_t pos=16+(size_t)((DWORD*)f.data())[3]*2;
    while(pos+8<=f.size()){
        DWORD tag,n; memcpy(&tag,&f[pos],4); memcpy(&n,&f[pos+4],4); pos+=8;
        if(n>f.size()-pos) break;
        if(tag==want) return Bytes(f.begin()+pos,f.begin()+pos+n);
        pos+=n;
    }
    return Bytes();
}
static std::wstring ClipText(const Item& it){
    Bytes b=PartOf(it,P_TEXT); if(b.size()<2) return L"";
    const wchar_t* p=(const wchar_t*)b.data(); std::wstring s(p,wcsnlen(p,b.size()/2)),o;
    for(wchar_t c:s){ if(c==L'\r') continue; if(c==L'\n') o+=L'\r'; o+=c; }
    while(!o.empty()&&(o.back()==L'\r'||o.back()==L'\n')) o.pop_back();
    return o;
}

// ---------- RTF ----------
static void RtfChar(std::string& o,wchar_t c){
    if(c==L'\\'||c==L'{'||c==L'}'){ o+='\\'; o+=(char)c; }
    else if(c==L'\n') o+="\\par\n";
    else if(c==L'\t') o+="\\tab ";
    else if(c>=128) o+="\\u"+std::to_string((short)c)+"?";
    else if(c!=L'\r') o+=(char)c;
}
static std::string RtfDoc(const std::string& body,const std::string& colors){
    return "{\\rtf1\\ansi\\uc1\\deff0{\\fonttbl{\\f0 Calibri;}{\\f1 Consolas;}}{\\colortbl;"+colors+"}\\f0\\fs22 "+body+"}";
}
// value of a CSS property inside a tag's style text
static std::wstring Css(const std::wstring& s,const std::wstring& name){
    for(size_t p=0;(p=s.find(name+L":",p))!=std::wstring::npos;p++){
        if(p&&s[p-1]!=L';'&&s[p-1]!=L' '&&s[p-1]!=L'"'&&s[p-1]!=L'\'') continue; // e.g. background-color
        size_t a=p+name.size()+1,b=s.find_first_of(L";\"",a);
        while(a<s.size()&&s[a]==L' ') a++;
        return s.substr(a,(b==std::wstring::npos?s.size():b)-a);
    }
    return L"";
}
// basic formatting of copied web/editor text: bold, italic, underline, colour, code font, lines
static std::string HtmlToRtf(const Bytes& raw){
    std::string u(raw.begin(),raw.end());
    size_t a=u.find("<!--StartFragment"),b=u.find("<!--EndFragment");
    if(a==std::string::npos) a=u.find('<'); if(a==std::string::npos) return "";
    u=u.substr(a,b!=std::string::npos&&b>a?b-a:std::string::npos);
    int n=MultiByteToWideChar(CP_UTF8,0,u.data(),(int)u.size(),NULL,0); std::wstring h(n,0);
    MultiByteToWideChar(CP_UTF8,0,u.data(),(int)u.size(),&h[0],n);
    // the wrapper around the fragment tells whether spaces and new lines matter
    std::string all(raw.begin(),raw.end()); bool preAll=all.find("white-space: pre")!=std::string::npos||all.find("<pre")!=std::string::npos;
    std::string o,colors; int ncol=0,pre=preAll?1:0; bool start=true,space=false;
    std::vector<std::pair<std::wstring,bool>> open; // tag, raised 'pre'
    for(size_t i=0;i<h.size();i++){
        wchar_t c=h[i];
        if(c==L'<'){
            if(h.compare(i,4,L"<!--")==0){ size_t e=h.find(L"-->",i); if(e==std::wstring::npos) break; i=e+2; continue; }
            size_t e=h.find(L'>',i); if(e==std::wstring::npos) break;
            std::wstring t=h.substr(i+1,e-i-1); i=e;
            for(auto& x:t) x=towlower(x);
            bool end=!t.empty()&&t[0]==L'/'; if(end) t.erase(0,1);
            std::wstring name=t.substr(0,t.find_first_of(L" \r\n\t/"));
            if(!end&&(name==L"style"||name==L"script"||name==L"title")){ size_t q=h.find(L"</",i); if(q==std::wstring::npos) break; q=h.find(L'>',q); if(q==std::wstring::npos) break; i=q; continue; }
            bool block=name==L"p"||name==L"div"||name==L"li"||name==L"tr"||name==L"pre"||name==L"ul"||name==L"ol"||(name.size()==2&&name[0]==L'h'&&iswdigit(name[1]));
            if(name==L"br"){ o+="\\par\n"; start=true; space=false; continue; }
            if(block&&!start){ o+="\\par\n"; start=true; space=false; }
            if(name==L"meta"||name==L"img"||name==L"hr"||name==L"input"||name==L"link"||(!t.empty()&&t.back()==L'/')) continue;
            if(end){
                size_t k=open.size(); while(k&&open[k-1].first!=name) k--;
                if(k) while(open.size()>=k){ if(open.back().second) pre--; open.pop_back(); o+="}"; }
                continue;
            }
            std::wstring w=Css(t,L"font-weight"),col=Css(t,L"color"),ws=Css(t,L"white-space");
            o+="{";
            if(name==L"b"||name==L"strong"||name==L"th"||(name.size()==2&&name[0]==L'h'&&iswdigit(name[1]))||w==L"bold"||_wtoi(w.c_str())>=600) o+="\\b ";
            if(name==L"i"||name==L"em"||Css(t,L"font-style")==L"italic") o+="\\i ";
            if(name==L"u"||Css(t,L"text-decoration").find(L"underline")!=std::wstring::npos) o+="\\ul ";
            if(name==L"pre"||name==L"code") o+="\\f1 ";
            int r=-1,g=0,bl=0;
            if(swscanf(col.c_str(),L"#%2x%2x%2x",(unsigned*)&r,(unsigned*)&g,(unsigned*)&bl)!=3&&swscanf(col.c_str(),L"rgb(%d, %d, %d",&r,&g,&bl)!=3) r=-1;
            if(r>=0){ colors+="\\red"+std::to_string(r)+"\\green"+std::to_string(g)+"\\blue"+std::to_string(bl)+";"; o+="\\cf"+std::to_string(++ncol)+" "; }
            if(name==L"li") o+="\\bullet  ";
            bool isPre=name==L"pre"||ws.compare(0,3,L"pre")==0; if(isPre) pre++;
            open.push_back({name,isPre});
            continue;
        }
        if(c==L'&'){
            size_t e=h.find(L';',i);
            if(e!=std::wstring::npos&&e-i<10){
                std::wstring k=h.substr(i+1,e-i-1); long v=0;
                if(k==L"amp") v=L'&'; else if(k==L"lt") v=L'<'; else if(k==L"gt") v=L'>'; else if(k==L"quot") v=L'"'; else if(k==L"nbsp") v=0xA0;
                else if(k.size()>1&&k[0]==L'#') v=k[1]==L'x'?wcstol(k.c_str()+2,NULL,16):wcstol(k.c_str()+1,NULL,10);
                if(v){
                    if(space){ o+=' '; space=false; }
                    if(v>0xFFFF){ v-=0x10000; RtfChar(o,(wchar_t)(0xD800+(v>>10))); v=0xDC00+(v&0x3FF); }
                    RtfChar(o,(wchar_t)v); start=false; i=e; continue;
                }
            }
        }
        if(!pre&&iswspace(c)&&c!=0xA0){ if(!start) space=true; continue; }
        if(space){ o+=' '; space=false; }
        RtfChar(o,c); start=c==L'\n';
    }
    for(size_t k=0;k<open.size();k++) o+="}";
    return RtfDoc(o,colors);
}
static std::string ClipRtf(const Item& it){
    Bytes r=PartOf(it,P_RTF);
    while(!r.empty()&&!r.back()) r.pop_back();
    if(!r.empty()) return std::string(r.begin(),r.end());
    Bytes h=PartOf(it,P_HTML); if(!h.empty()){ std::string s=HtmlToRtf(h); if(!s.empty()) return s; }
    std::string body; for(wchar_t c:ClipText(it)) RtfChar(body,c);
    return RtfDoc(body,"");
}
static DWORD CALLBACK RtfOut(DWORD_PTR c,LPBYTE p,LONG n,LONG* done){ ((std::string*)c)->append((char*)p,n); *done=n; return 0; }
// a hidden RichEdit control joins the clips, so fonts and colours of each one stay right
static std::string MergeRtf(const std::vector<Item>& t){
    if(t.size()==1) return ClipRtf(t[0]); // one clip: written exactly as it is
    LoadLibraryW(L"Msftedit.dll");
    HWND re=CreateWindowExW(0,L"RICHEDIT50W",L"",ES_MULTILINE,0,0,100,100,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if(!re) return "";
    SendMessageW(re,EM_EXLIMITTEXT,0,0x7FFFFFF0);
    for(size_t i=0;i<t.size();i++){
        SendMessageW(re,EM_SETSEL,(WPARAM)-1,-1);
        if(i){
            GETTEXTLENGTHEX q={GTL_NUMCHARS|GTL_PRECISE,1200};
            for(;;){
                LONG n=(LONG)SendMessageW(re,EM_GETTEXTLENGTHEX,(WPARAM)&q,0); if(n<1) break;
                wchar_t last[4]={}; SendMessageW(re,EM_SETSEL,n-1,n); SendMessageW(re,EM_GETSELTEXT,0,(LPARAM)last);
                if(last[0]!=L'\r') break;
                SendMessageW(re,EM_REPLACESEL,FALSE,(LPARAM)L"");
            }
            SendMessageW(re,EM_SETSEL,(WPARAM)-1,-1);
            SendMessageW(re,EM_REPLACESEL,FALSE,(LPARAM)L"\r\r\r\r"); // three empty lines
        }
        std::string s=ClipRtf(t[i]); SETTEXTEX st={ST_SELECTION,CP_ACP};
        SendMessageW(re,EM_SETTEXTEX,(WPARAM)&st,(LPARAM)s.c_str());
    }
    std::string out; EDITSTREAM es={(DWORD_PTR)&out,0,RtfOut};
    SendMessageW(re,EM_STREAMOUT,SF_RTF,(LPARAM)&es);
    DestroyWindow(re); return out;
}

// ---------- files ----------
static bool WriteAll(const std::wstring& p,const void* d,size_t n){
    HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h==INVALID_HANDLE_VALUE) return false;
    DWORD got=0; bool ok=WriteFile(h,d,(DWORD)n,&got,NULL)&&got==n; CloseHandle(h);
    if(!ok) DeleteFileW(p.c_str()); return ok;
}
static bool SaveJpg(const Bytes& png,const std::wstring& path){
    IStream* s=SHCreateMemStream(png.data(),(UINT)png.size()); if(!s) return false;
    Gdi(); bool ok=false;
    {
        Gdiplus::Bitmap img(s);
        if(img.GetLastStatus()==Gdiplus::Ok){
            Gdiplus::Bitmap flat(img.GetWidth(),img.GetHeight(),PixelFormat24bppRGB);
            { Gdiplus::Graphics g(&flat); g.Clear(Gdiplus::Color(255,255,255,255)); g.DrawImage(&img,0,0,img.GetWidth(),img.GetHeight()); }
            CLSID jpg={0x557cf401,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            GUID quality={0x1d5be4b5,0xfa4a,0x452d,{0x9c,0xdd,0x5d,0xb3,0x51,0x05,0xe7,0xeb}};
            ULONG q=92; Gdiplus::EncoderParameters e; e.Count=1;
            e.Parameter[0]={quality,1,Gdiplus::EncoderParameterValueTypeLong,&q};
            ok=flat.Save(path.c_str(),&jpg,&e)==Gdiplus::Ok;
        }
    }
    s->Release(); return ok;
}
// Save As; remembers the last folder under 'key'. ext returns the chosen type
static bool AskSave(HWND owner,const wchar_t* key,int folder,const wchar_t* filter,const wchar_t* e1,const wchar_t* e2,bool many,std::wstring& path,std::wstring& ext){
    wchar_t dir[MAX_PATH]=L""; GetPrivateProfileStringW(L"Export",key,L"",dir,MAX_PATH,IniPath().c_str());
    DWORD at=GetFileAttributesW(dir);
    if(!dir[0]||at==INVALID_FILE_ATTRIBUTES||!(at&FILE_ATTRIBUTE_DIRECTORY)) SHGetFolderPathW(NULL,folder,NULL,0,dir);
    SYSTEMTIME t; GetLocalTime(&t); wchar_t f[MAX_PATH];
    wsprintfW(f,L"Clip_%04d%02d%02d_%02d%02d%02d",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
    OPENFILENAMEW o={}; o.lStructSize=sizeof o; o.hwndOwner=owner; o.lpstrFile=f; o.nMaxFile=MAX_PATH;
    o.lpstrFilter=filter; o.lpstrInitialDir=dir; o.lpstrDefExt=e1; o.lpstrTitle=L"Save As";
    o.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(many?0:OFN_OVERWRITEPROMPT);
    if(!GetSaveFileNameW(&o)) return false;
    path=f;
    const wchar_t* x=PathFindExtensionW(f);
    if(*x&&(!lstrcmpiW(x+1,e1)||!lstrcmpiW(x+1,e2)||(!lstrcmpiW(e2,L"jpg")&&!lstrcmpiW(x+1,L"jpeg")))){
        ext=x+1; path.resize(x-f);
    } else ext=o.nFilterIndex==2?e2:e1;
    std::wstring d=path.substr(0,path.find_last_of(L'\\')+1);
    WritePrivateProfileStringW(L"Export",key,d.c_str(),IniPath().c_str());
    return true;
}
static void Say(HWND owner,const std::wstring& s,UINT icon){ MessageBoxW(owner,s.c_str(),L"Clipboard Manager",MB_OK|MB_TOPMOST|icon); }

static void ExportText(HWND owner,const std::vector<Item>& t){
    std::wstring path,ext;
    if(!AskSave(owner,L"TextDir",CSIDL_PERSONAL,L"Rich Text (*.rtf)\0*.rtf\0Plain Text (*.txt)\0*.txt\0",L"rtf",L"txt",false,path,ext)) return;
    std::string out;
    if(!lstrcmpiW(ext.c_str(),L"rtf")) out=MergeRtf(t);
    else {
        std::wstring s; for(size_t i=0;i<t.size();i++){ if(i) s+=L"\r\n\r\n\r\n\r\n"; s+=ClipText(t[i]); }
        int n=WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),NULL,0,NULL,NULL);
        out.assign(n+3,0); memcpy(&out[0],"\xEF\xBB\xBF",3);
        WideCharToMultiByte(CP_UTF8,0,s.data(),(int)s.size(),&out[3],n,NULL,NULL);
    }
    if(out.empty()||!WriteAll(path+L"."+ext,out.data(),out.size())) Say(owner,L"Save failed.",MB_ICONWARNING);
}
static void ExportImages(HWND owner,const std::vector<Item>& t,size_t skipped){
    std::wstring path,ext; bool many=t.size()>1;
    if(!AskSave(owner,L"ImageDir",CSIDL_MYPICTURES,L"PNG image (*.png)\0*.png\0JPG image (*.jpg)\0*.jpg\0",L"png",L"jpg",many,path,ext)) return;
    HWND d=NULL,label=NULL,bar=NULL;
    if(many){
        INITCOMMONCONTROLSEX ic={sizeof ic,ICC_PROGRESS_CLASS}; InitCommonControlsEx(&ic);
        d=Dlg(owner,360,120);
        label=Ctl(d,L"STATIC",L"",SS_CENTER,10,16,340,22,0);
        bar=Ctl(d,PROGRESS_CLASSW,L"",0,20,44,320,18,0);
        Ctl(d,L"BUTTON",L"Cancel",WS_TABSTOP,139,78,82,28,IDCANCEL);
        SendMessageW(bar,PBM_SETRANGE32,0,(LPARAM)t.size());
        ShowWindow(d,SW_SHOW);
    }
    size_t done=0,failed=0; int num=1;
    for(size_t i=0;i<t.size();i++){
        if(d){
            SetWindowTextW(label,(L"Saving image "+std::to_wstring(i+1)+L" of "+std::to_wstring(t.size())+L"  ("+std::to_wstring(i*100/t.size())+L"%)").c_str());
            Pump(d); UpdateWindow(d); if(g_dlgAns) break;
        }
        std::wstring file=path+L"."+ext;
        if(many) do file=path+L" ("+std::to_wstring(num++)+L")."+ext; while(PathFileExistsW(file.c_str())); // never overwrites
        Bytes png=PartOf(t[i],P_PNG);
        bool ok=!png.empty()&&(!lstrcmpiW(ext.c_str(),L"png")?WriteAll(file,png.data(),png.size()):SaveJpg(png,file));
        if(ok) done++; else failed++;
        if(d) SendMessageW(bar,PBM_SETPOS,i+1,0);
    }
    bool cancelled=d&&g_dlgAns;
    if(d) DestroyWindow(d);
    GdiDone();
    if(many){
        std::wstring s=cancelled?L"Save cancelled.":failed?L"Save finished with errors.":L"Successfully saved.";
        s+=L"\n\nImages saved: "+std::to_wstring(done)+L" of "+std::to_wstring(t.size());
        if(failed) s+=L"\nFailed: "+std::to_wstring(failed);
        if(skipped) s+=L"\nFiles/folders skipped: "+std::to_wstring(skipped);
        s+=L"\nFolder: "+path.substr(0,path.find_last_of(L'\\'));
        Say(owner,s,failed?MB_ICONWARNING:MB_ICONINFORMATION);
    } else if(failed) Say(owner,L"Save failed.",MB_ICONWARNING);
}
static bool CanExport(const std::vector<Item>& t){
    for(auto& it:t) if(it.kind!=K_FILES) return true;
    return false;
}
static void ExportClips(HWND owner,std::vector<Item> t){
    if(g_confirm) return;
    std::vector<Item> text,img; size_t skipped=0;
    for(auto& it:t){ if(it.kind==K_IMAGE) img.push_back(it); else if(it.kind==K_FILES) skipped++; else text.push_back(it); }
    g_confirm=true; // keeps the history window open and blocks delete meanwhile
    if(!text.empty()) ExportText(owner,text);
    if(!img.empty()) ExportImages(owner,img,skipped);
    g_confirm=false; SetFocus(owner==g_win?g_edit:owner);
}
