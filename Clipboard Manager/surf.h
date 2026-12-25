// Ctrl+Shift+Up/Down: hold, tap to walk history (preview only), release to paste, Esc cancels
static ULONGLONG g_last=0;   // item pasted by the previous surf
static int g_si=0;
static void EndSurf(){
    g_surf=false; KillTimer(g_main,4); ClosePreview(); GdiDone();
}
// is this clip one of the kinds ticked in Settings > Option?
static bool QuickKind(Item& it){
    if(g_kinds==PASTE_ALL) return true;
    bool text=it.kind==K_TEXT||it.kind==K_RICH;
    if((g_kinds&1)&&text) return true;
    if((g_kinds&2)&&it.kind==K_IMAGE) return true;
    if((g_kinds&4)&&it.kind==K_FILES) return true;
    if((g_kinds&24)&&text){
        LoadBody(it);
        return ((g_kinds&8)&&IsCode(it.body))||((g_kinds&16)&&IsLink(it.body));
    }
    return false;
}
static void Surf(int dir){
    if(g_confirm) return;
    if(!g_surf){
        HWND fg=GetForegroundWindow(); if(fg!=g_win&&fg!=g_prev&&fg!=g_mini) g_target=fg;
        ShowWindow(g_win,SW_HIDE); ShowWindow(g_mini,SW_HIDE);
        SetWindowTextW(g_edit,L""); g_filter=0; Reload();
        g_batch=true; // may read every clip
        g_view.erase(std::remove_if(g_view.begin(),g_view.end(),[](int i){ return !QuickKind(g_items[i]); }),g_view.end());
        EndBatch();
        if(g_view.empty()) return;
        // start from the last pasted clip (else the newest), even if it is not listed now
        int from=0;
        for(int n=0;n<(int)g_items.size();n++) if(g_items[n].id==g_last){ from=n; break; }
        if(dir>0) g_si=(int)(std::upper_bound(g_view.begin(),g_view.end(),from)-g_view.begin());
        else g_si=(int)(std::lower_bound(g_view.begin(),g_view.end(),from)-g_view.begin())-1;
        g_surf=true;
    } else g_si+=dir;
    if(g_si>=(int)g_view.size()) g_si=(int)g_view.size()-1;
    if(g_si<0) g_si=0;
    ShowPreview(g_si);
    SetTimer(g_main,4,30,NULL);
}
static void SurfTick(){
    if(!g_surf) return;
    if(GetAsyncKeyState(VK_CONTROL)<0||GetAsyncKeyState(VK_SHIFT)<0||GetAsyncKeyState(VK_MENU)<0||GetAsyncKeyState(VK_LWIN)<0||GetAsyncKeyState(VK_RWIN)<0){ SetTimer(g_main,4,30,NULL); return; }
    if(g_si>=0&&g_si<(int)g_view.size()){ g_last=g_items[g_view[g_si]].id; Act(g_si,true,false); }
    EndSurf();
}
