#include "pch.h"
#include "WindowState.h"
#include <cassert>
#include <cstdio>
int main(){
    WindowStateManager s;
    std::vector<WindowInfo> w;
    for(int i=1;i<=4;i++){
        WindowInfo x{}; x.hwnd=(HWND)(UINT_PTR)i; x.processId=i==4?9:7;
        x.appName=x.appKey=i==4?L"Explorer":L"Chat";x.title=L"相同标题";w.push_back(x);
    }
    auto a=w[0].hwnd,b=w[1].hwnd,c=w[2].hwnd,d=w[3].hwnd;
    auto v=s.BuildViewModel(w,true);assert(v.mainGroups.size()==2&&v.mainGroups[0].windows.size()==3);
    std::reverse(w.begin(),w.end());v=s.BuildViewModel(w,true);assert(v.mainGroups.front().windows.front().hwnd==a);
    auto g=s.SplitWindowToNewGroup(b,L"学习与资料");s.AssignWindowToGroup(d,g);
    s.SetWindowPinned(a,true);s.SetWindowStowed(c,true);v=s.BuildViewModel(w,true);
    assert(v.mainGroups.size()==2&&v.mainGroups.front().windows[0].hwnd==a&&v.mainGroups.front().isPinned);
    assert(v.stowedWindows.size()==1&&v.stowedWindows[0].hwnd==c);
    assert(v.mainGroups[1].name==L"学习与资料"&&v.mainGroups[1].windows.size()==2);
    s.SaveToIni(L".\\build\\model-test.ini");
    WindowStateManager r;r.LoadFromIni(L".\\build\\model-test.ini",[](HWND,DWORD){return true;});
    assert(r.IsWindowPinned(a)&&r.IsWindowStowed(c)&&r.WindowCustomGroupName(b)==L"学习与资料");
    r.SetWindowPinned(a,false);r.UnstowAll();r.DissolveCustomGroup(g);v=r.BuildViewModel(w,true);
    assert(v.stowedWindows.empty()&&v.mainGroups.size()==2&&!r.IsWindowPinned(a));
    r.SetWindowPinned(a,true);w[3].processId=99;v=r.BuildViewModel(w,true);assert(!r.IsWindowPinned(a));
    puts("PASS same title, stable order, grouping, pinned, shelf, Unicode, restore, reused handle");
}
