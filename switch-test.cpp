#include "pch.h"
#include "Settings.h"
#include "AppGrouping.h"
#include "WindowState.h"
#include "VirtualDesktops.h"
#include <map>
#include <future>
#include <dwmapi.h>
#include <gdiplus.h>
#include <cstdio>
#define private public
#include "TaskView.h"
#undef private
#define CHECK(a) do{if(!(a)){printf("Failed %d: %s\n",__LINE__,#a);return 1;}}while(0)
int check(){
    auto path=L".\\build\\switch-test-"+std::to_wstring(GetCurrentProcessId())+L".ini";
    Settings::SetCustomPath(path);
    auto instance=GetModuleHandleW(nullptr);
    TaskView v;CHECK(v.Initialize(instance));
    HWND h[3];
    for(int i=0;i<3;i++){
        h[i]=CreateWindowExW(WS_EX_APPWINDOW,L"STATIC",L"Test • 同名窗口",WS_OVERLAPPEDWINDOW,40+50*i,80,320,190,nullptr,nullptr,instance,nullptr);
        CHECK(h[i]);ShowWindow(h[i],SW_SHOWNOACTIVATE);
        v.recent[h[i]]={GetCurrentProcessId(),UINT64(i+1)};
    }
    v.state.Options(h[1]).display=1;
    v.state.Options(h[0]).display=2;
    v.loaded=true;
    v.ActivateWindow(h[2]);v.Open();CHECK(v.Visible());
    CHECK(v.sourceWindow==h[2]);
    int gi=-1;
    for(int i=0;i<int(v.m_cells.size());++i){
        auto& g=v.m_groups[i];
        if(g.windows.size()==3&&g.windows.front().processId==GetCurrentProcessId())gi=i;
    }
    CHECK(gi>=0);
    auto& g=v.m_groups[gi];
    CHECK(g.windows[v.targets[gi]].hwnd==h[1]);
    auto preview=[&](HWND h){for(auto& t:v.m_thumbs)if(t.hwnd==h)return bool(t.shown&&t.thumb);return false;};
    CHECK(!preview(h[1]));
    v.Expand(gi);CHECK(!preview(h[1])&&preview(h[0])&&preview(h[2]));
    v.ToggleIcons();CHECK(!preview(h[1])&&preview(h[0])&&!preview(h[2]));
    v.Collapse();v.ToggleIcons();CHECK(!preview(h[1]));
    RECT r=v.m_cells[gi].rect;
    auto p=MAKELPARAM((r.left+r.right)/2,(r.top+r.bottom)/2);
    SendMessageW(v.m_hwnd,WM_LBUTTONDOWN,MK_LBUTTON,p);
    SendMessageW(v.m_hwnd,WM_LBUTTONUP,0,p);
    printf("vis=%d fg=%p expect=%p old=%p overlay=%p group=%d rect=%ld %ld %ld %ld\n",v.Visible(),GetForegroundWindow(),h[1],h[2],v.m_hwnd,gi,r.left,r.top,r.right,r.bottom);Sleep(40);printf("fg2=%p\n",GetForegroundWindow());CHECK(!v.Visible()&&GetForegroundWindow()==h[1]);
    for(auto w:h)DestroyWindow(w);
    DeleteFileW(path.c_str());
    puts("PASS three live same-title windows, mixed preview overrides, no content in logo mode, single click activates previous window");
    return 0;
}
int main(){
    SetProcessDPIAware();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput init;ULONG_PTR token=0;
    Gdiplus::GdiplusStartup(&token,&init,nullptr);
    int rc=check();
    Gdiplus::GdiplusShutdown(token);CoUninitialize();return rc;
}


