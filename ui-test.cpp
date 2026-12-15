#include "pch.h"
#include "Settings.h"
#include "AppGrouping.h"
#include "WindowState.h"
#include "VirtualDesktops.h"
#include <map>
#include <future>
#include <dwmapi.h>
#include <cstdio>
#define private public
#include "TaskView.h"
#undef private
#define CHECK(a) do{if(!(a)){printf("Failed %d: %s\n",__LINE__,#a);return 1;}}while(0)
int main(){
 TaskView v;
 auto& s=v.state;
 std::map<HWND,int> z;
 std::vector<WindowInfo> ws;
 for(int n=1;n<=6;n++){
    WindowInfo x{}; x.hwnd=HWND(UINT_PTR(n));x.processId=123;x.title=L"同名";x.appKey=x.appName=L"Codex";
    ws.push_back(x);z[x.hwnd]=n;
    s.SetWindowPinned(x.hwnd,true);
    v.Remember(x.hwnd,x.processId);
 }
 auto a=ws[0].hwnd,b=ws[1].hwnd,c=ws[2].hwnd,d=ws[3].hwnd,e=ws[4].hwnd,f=ws[5].hwnd;
 for(auto h:{d,e,f}){s.MoveTo(h,h==d?3:h==e?1:2);s.SetWindowPinned(h,false);s.SetWindowPinned(h,true);}
 auto m=s.BuildViewModel(ws,true);
 CHECK(m.mainGroups.size()==3&&m.stowedWindows.size()==3);
 CHECK(s.Options(d).side==3&&s.Options(e).side==1&&s.Options(f).side==0);
 v.m_groups=m.mainGroups; v.sideStart=3;
 auto id=[&](int i){return v.m_groups[i].windows[0].hwnd;};
 v.OrderCards(z);CHECK(id(0)==c&&id(1)==b&&id(2)==a);
 v.Remember(a,123);v.OrderCards(z);CHECK(id(0)==a&&id(1)==c);
 s.Options(b).priority=s.Options(c).priority=1;
 v.OrderCards(z);CHECK(id(0)==c&&id(1)==b&&id(2)==a);
 v.Remember(b,123);v.OrderCards(z);CHECK(id(0)==b&&id(1)==c);
 s.Options(b).slot=2;v.OrderCards(z);CHECK(id(0)==c&&id(1)==b);
 AppGroup g;g.windows.assign(ws.begin(),ws.begin()+3);v.m_groups={g};
 v.sourceWindow=b;v.BuildShortcuts(z);CHECK(v.targets[0]==0);
 v.sourceWindow=a;v.BuildShortcuts(z);CHECK(v.targets[0]==1);
 v.sourceWindow=nullptr;v.BuildShortcuts(z);CHECK(v.targets[0]==1);
 s.Options(b).alias=L"法语 & 语法";s.Options(b).display=1;s.Options(e).display=2;
 CHECK(v.IsLogo(b)&&!v.IsLogo(a));v.iconsOnly=true;CHECK(v.IsLogo(a)&&v.IsLogo(b)&&!v.IsLogo(e));
 auto path=L".\\build\\ui-test.ini";
 s.SaveToIni(path); WindowStateManager reload;
 reload.LoadFromIni(path,[](HWND,DWORD pid){return pid==123;});
 CHECK(reload.Options(b).alias==s.Options(b).alias&&reload.Options(b).display==1);
 CHECK(reload.Options(b).priority==1&&reload.Options(b).slot==2);
 CHECK(reload.Options(d).side==3&&reload.Options(e).side==1&&reload.Options(e).display==2);
 CHECK(reload.IsWindowPinned(f)&&reload.IsWindowStowed(f));
 puts("PASS recent shortcut, same-title, four zones, pin, priority, tie, slot, logo overrides, aliases, persistence");
}
