// Native child controls; REAPER retains its list, shortcuts, waveform and drag sources.
#include "common.h"
#include <shellapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <dwmapi.h>
#pragma comment(lib,"dwmapi.lib")
#include "../contract.h"
#include "../settings_layout.h"
#include <cstring>
#include "../editor_layout.h"
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <memory>
#include <array>
#include <cstdio>
using amwin::Json;
namespace {
struct AMWinValue {
  const Json* value;
  amcontract::Kind kind() const {
    if(!value)return amcontract::Kind::missing;
    if(value->is_object())return amcontract::Kind::object;
    if(value->is_array())return amcontract::Kind::array;
    if(value->is_string())return amcontract::Kind::string;
    if(value->is_boolean())return amcontract::Kind::boolean;
    if(value->is_number() && std::isfinite(value->get<double>()))return amcontract::Kind::number;
    return amcontract::Kind::null_value;
  }
  AMWinValue child(const char* name) const { auto found=value->find(name);return {found==value->end()?nullptr:&*found}; }
  std::size_t size() const { return value->size(); }
  double number() const { return value->get<double>(); }
  AMWinValue at(std::size_t index) const { return {&value->at(index)}; }
};

std::deque<std::string> events;
void enqueue(const std::string& value){if(events.size()==64)events.pop_front();events.push_back(value);}
bool (*isDarkMode)()=nullptr;
bool (*osDarkMode)()=nullptr;
bool useDarkMode(){return isDarkMode && isDarkMode();}
bool useOsDarkMode(){
  if(osDarkMode)return osDarkMode();
  using ShouldAppsUseDarkMode=bool (WINAPI*)();
  static const auto shouldAppsUseDarkMode=reinterpret_cast<ShouldAppsUseDarkMode>(
    GetProcAddress(GetModuleHandleW(L"uxtheme.dll"),MAKEINTRESOURCEA(132)));
  return !shouldAppsUseDarkMode || shouldAppsUseDarkMode();
}
// DarkMode_Explorer paints control faces using the Windows app theme.
bool effectiveDarkMode(){return useDarkMode() && useOsDarkMode();}
constexpr COLORREF darkBackground=RGB(0x2B,0x2B,0x2B);

const wchar_t* registerDialogClass(const wchar_t* name,WNDPROC proc){
  HINSTANCE instance=amwin::module();
  WNDCLASSW wc{};
  if(!GetClassInfoW(instance,name,&wc)){
    wc.lpfnWndProc=proc;wc.hInstance=instance;wc.lpszClassName=name;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hbrBackground=nullptr;
    RegisterClassW(&wc);
  }
  return name;
}
DWORD pushToggleStyle([[maybe_unused]] DWORD checkboxStyle=BS_AUTOCHECKBOX){
  // Owner-draw keeps the push-button appearance across theme changes.
  return BS_OWNERDRAW;
}
LRESULT CALLBACK darkPushToggleProc(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR id,DWORD_PTR checked){
  // Owner-drawn buttons need to retain the check state supplied by update().
  if(m==BM_GETCHECK)return static_cast<LRESULT>(checked);
  if(m==BM_SETCHECK){
    if(p!=checked){SetWindowSubclass(w,darkPushToggleProc,id,p);InvalidateRect(w,nullptr,FALSE);}
    return 0;
  }
  if(m==WM_NCDESTROY)RemoveWindowSubclass(w,darkPushToggleProc,id);
  return DefSubclassProc(w,m,p,l);
}
void preparePushToggle(HWND control){
  SetWindowSubclass(control,darkPushToggleProc,1,BST_UNCHECKED);
}
void flushPresetPaint(HWND window){
  RedrawWindow(window,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
}
void themeComboDropdown(HWND combo){
  const wchar_t* name=effectiveDarkMode()?L"DarkMode_Explorer":nullptr;
  if(name)SetWindowTheme(combo,name,nullptr);
  COMBOBOXINFO info{sizeof(info)};
  if(GetComboBoxInfo(combo,&info) && info.hwndList)SetWindowTheme(info.hwndList,name,nullptr);
}
BOOL CALLBACK themeControl(HWND control,LPARAM themeName){
  const auto name=reinterpret_cast<const wchar_t*>(themeName);
  SetWindowTheme(control,name,nullptr);
  COMBOBOXINFO combo{sizeof(combo)};
  if(GetComboBoxInfo(control,&combo) && combo.hwndList)SetWindowTheme(combo.hwndList,name,nullptr);
  return TRUE;
}
BOOL CALLBACK invalidateControl(HWND control,LPARAM){
  InvalidateRect(control,nullptr,TRUE);
  return TRUE;
}
void applyControlThemes(HWND window,HWND tooltip,const wchar_t* name){
  SetWindowTheme(window,name,nullptr);
  EnumChildWindows(window,themeControl,reinterpret_cast<LPARAM>(name));
  if(tooltip)SetWindowTheme(tooltip,name,nullptr);
  EnumChildWindows(window,invalidateControl,0);
  InvalidateRect(window,nullptr,TRUE);
}
void applyLightTheme(HWND window,HWND tooltip=nullptr){
  applyControlThemes(window,tooltip,nullptr);
}
void applyDarkTheme(HWND window,HWND tooltip=nullptr){
  applyControlThemes(window,tooltip,L"DarkMode_Explorer");
  if(!(GetWindowLongPtrW(window,GWL_STYLE)&WS_CHILD)){
    constexpr DWORD immersiveDarkMode=20; // DWMWA_USE_IMMERSIVE_DARK_MODE
    const BOOL enabled=TRUE;
    DwmSetWindowAttribute(window,immersiveDarkMode,&enabled,sizeof(enabled));
  }
}
HBRUSH darkBackgroundBrush(){
  static const HBRUSH brush=CreateSolidBrush(darkBackground);
  return brush;
}
LRESULT dialogEraseBackground(HWND window,WPARAM wParam){
  RECT client{};
  GetClientRect(window,&client);
  FillRect(reinterpret_cast<HDC>(wParam),&client,effectiveDarkMode()?darkBackgroundBrush():GetSysColorBrush(COLOR_BTNFACE));
  return 1;
}
LRESULT dialogControlColor(HWND window,UINT message,WPARAM wParam,LPARAM lParam){
  HDC dc=reinterpret_cast<HDC>(wParam);
  if(!effectiveDarkMode()){
    // Preserve the system text colors, including disabled edit text.
    const auto result=DefWindowProcW(window,message,wParam,lParam);
    if(message!=WM_CTLCOLORSTATIC && message!=WM_CTLCOLORBTN)return result;
    SetBkMode(dc,TRANSPARENT);
    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
  }
  COLORREF text=RGB(0xF2,0xF2,0xF2);
  HWND control=reinterpret_cast<HWND>(lParam);
  if(control && !IsWindowEnabled(control)){
    wchar_t cls[32]{};
    if(GetClassNameW(control,cls,32) && !lstrcmpiW(cls,L"Edit"))text=RGB(0x9E,0x9E,0x9E);
  }
  SetTextColor(dc,text);
  SetBkColor(dc,darkBackground);
  return reinterpret_cast<LRESULT>(darkBackgroundBrush());
}
bool drawPushToggle(const DRAWITEMSTRUCT* item){
  if(!item || item->CtlType!=ODT_BUTTON)return false;
  HWND button=item->hwndItem;
  const auto style=GetWindowLongPtrW(button,GWL_STYLE);
  if((style&BS_TYPEMASK)!=BS_OWNERDRAW)return false;
  HDC dc=item->hDC;
  const bool pressed=(item->itemState&ODS_SELECTED) || SendMessageW(button,BM_GETCHECK,0,0)==BST_CHECKED;
  const bool disabled=(item->itemState&ODS_DISABLED)!=0;
  const bool dark=effectiveDarkMode();
  const int saved=SaveDC(dc);
  RECT face=item->rcItem;
  if(dark){
    const COLORREF fill=disabled?RGB(0x32,0x32,0x32):pressed?RGB(0x2B,0x2B,0x2B):
                        (item->itemState&ODS_HOTLIGHT)?RGB(0x4A,0x4A,0x4A):RGB(0x3D,0x3D,0x3D);
    const auto brush=reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,fill);
    FillRect(dc,&face,brush);
    SetDCBrushColor(dc,pressed?RGB(0x8A,0x8A,0x8A):RGB(0x6E,0x6E,0x6E));
    FrameRect(dc,&face,brush);
  }else if(auto theme=GetWindowTheme(button)){
    int state=pressed?PBS_PRESSED:disabled?PBS_DISABLED:(item->itemState&ODS_HOTLIGHT)?PBS_HOT:PBS_NORMAL;
    DrawThemeBackground(theme,dc,BP_PUSHBUTTON,state,&face,nullptr);
  }else DrawFrameControl(dc,&face,DFC_BUTTON,DFCS_BUTTONPUSH|(pressed?DFCS_PUSHED:0)|(disabled?DFCS_INACTIVE:0));

  if(auto font=SendMessageW(button,WM_GETFONT,0,0))SelectObject(dc,reinterpret_cast<HFONT>(font));
  const bool dimText=disabled || GetPropW(button,L"AMInactive")!=nullptr;
  const COLORREF text=dark?(dimText?RGB(0x9E,0x9E,0x9E):RGB(0xF2,0xF2,0xF2))
                          :GetSysColor(dimText?COLOR_GRAYTEXT:COLOR_BTNTEXT);
  SetBkMode(dc,TRANSPARENT);SetTextColor(dc,text);
  const auto label=amwin::text(button);
  RECT textRect=item->rcItem;
  UINT format=DT_CENTER|((item->itemState&ODS_NOACCEL)?DT_HIDEPREFIX:0);
  if(style&BS_MULTILINE){
    format|=DT_WORDBREAK;
    RECT bounds=textRect;
    int height=DrawTextW(dc,label.c_str(),-1,&bounds,format|DT_CALCRECT);
    textRect.top+=std::max(0L,(textRect.bottom-textRect.top-height)/2);
  }else format|=DT_SINGLELINE|DT_VCENTER;
  DrawTextW(dc,label.c_str(),-1,&textRect,format);
  if(item->itemState&ODS_FOCUS){RECT focus=item->rcItem;InflateRect(&focus,-3,-3);DrawFocusRect(dc,&focus);}
  RestoreDC(dc,saved);
  return true;
}
void drawCombo(const DRAWITEMSTRUCT& item){
  const bool dark=effectiveDarkMode();
  const bool disabled=(item.itemState&ODS_DISABLED)!=0;
  const bool face=item.itemID==static_cast<UINT>(-1) || (item.itemState&ODS_COMBOBOXEDIT);
  const bool selected=(item.itemState&ODS_SELECTED)!=0;
  RECT bounds=item.rcItem;
  // Native selection-field redraws can be clipped to the text area. Use the
  // same coordinates as a full face repaint so the label and arrow stay put.
  if(item.itemState&ODS_COMBOBOXEDIT)GetClientRect(item.hwndItem,&bounds);
  COLORREF fill,text;
  if(face){
    fill=dark?(disabled?RGB(0x32,0x32,0x32):RGB(0x3D,0x3D,0x3D)):GetSysColor(COLOR_WINDOW);
    text=dark?(disabled?RGB(0x9E,0x9E,0x9E):RGB(0xF2,0xF2,0xF2)):GetSysColor(COLOR_WINDOWTEXT);
  }else{
    fill=dark?(selected?RGB(0x4A,0x4A,0x4A):darkBackground):GetSysColor(selected?COLOR_HIGHLIGHT:COLOR_WINDOW);
    text=dark?RGB(0xF2,0xF2,0xF2):GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);
  }
  HDC dc=item.hDC;
  const int saved=SaveDC(dc);
  const auto brush=reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
  SetDCBrushColor(dc,fill);
  FillRect(dc,&bounds,brush);
  RECT labelRect=bounds;
  labelRect.left+=6;
  if(face){
    labelRect.right-=20;
    SetDCBrushColor(dc,dark?RGB(0x6E,0x6E,0x6E):RGB(0xAD,0xAD,0xAD));
    FrameRect(dc,&bounds,brush);
    const LONG cx=bounds.right-10,cy=(bounds.top+bounds.bottom)/2;
    const POINT arrow[]={{cx-5,cy-3},{cx+5,cy-3},{cx,cy+3}};
    SelectObject(dc,brush);
    SetDCBrushColor(dc,text);
    SelectObject(dc,GetStockObject(NULL_PEN));
    Polygon(dc,arrow,3);
  }
  const LRESULT index=face?SendMessageW(item.hwndItem,CB_GETCURSEL,0,0):static_cast<LRESULT>(item.itemID);
  if(index>=0){
    const LRESULT length=SendMessageW(item.hwndItem,CB_GETLBTEXTLEN,index,0);
    if(length>0){
      std::wstring label(static_cast<size_t>(length)+1,L'\0');
      const auto count=SendMessageW(item.hwndItem,CB_GETLBTEXT,index,reinterpret_cast<LPARAM>(label.data()));
      if(count>0){
        if(auto font=SendMessageW(item.hwndItem,WM_GETFONT,0,0))SelectObject(dc,reinterpret_cast<HFONT>(font));
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,text);
        DrawTextW(dc,label.data(),static_cast<int>(count),&labelRect,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
      }
    }
  }
  if(face && (item.itemState&ODS_FOCUS)){
    RECT focus=bounds;
    InflateRect(&focus,-2,-2);
    DrawFocusRect(dc,&focus);
  }
  RestoreDC(dc,saved);
}
// CBS_OWNERDRAWFIXED delegates the selection field and list rows to the
// parent. Paint the whole client here to include the native border and button.
LRESULT CALLBACK comboFaceProc(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR id,DWORD_PTR){
  if(m==WM_ERASEBKGND)return TRUE;
  if(m==WM_PAINT || m==WM_PRINTCLIENT){
    PAINTSTRUCT paint{};
    DRAWITEMSTRUCT item{};
    item.CtlType=ODT_COMBOBOX;
    item.itemID=static_cast<UINT>(-1);
    item.itemAction=ODA_DRAWENTIRE;
    item.hwndItem=w;
    item.itemState=IsWindowEnabled(w)?0:ODS_DISABLED;
    if(GetFocus()==w)item.itemState|=ODS_FOCUS;
    GetClientRect(w,&item.rcItem);
    item.hDC=p?reinterpret_cast<HDC>(p):BeginPaint(w,&paint);
    drawCombo(item);
    if(!p)EndPaint(w,&paint);
    return 0;
  }
  if(m==WM_NCDESTROY)RemoveWindowSubclass(w,comboFaceProc,id);
  return DefSubclassProc(w,m,p,l);
}
bool drawTabItem(const DRAWITEMSTRUCT& item){
  if(item.CtlType!=ODT_TAB)return false;
  wchar_t label[256]{};
  TCITEMW tc{};
  tc.mask=TCIF_TEXT;
  tc.pszText=label;
  tc.cchTextMax=ARRAYSIZE(label);
  TabCtrl_GetItem(item.hwndItem,item.itemID,&tc);

  const bool selected=TabCtrl_GetCurSel(item.hwndItem)==static_cast<int>(item.itemID);
  const bool dark=effectiveDarkMode();
  const COLORREF fill=dark?(selected?RGB(0x3D,0x3D,0x3D):darkBackground)
                          :GetSysColor(selected?COLOR_WINDOW:COLOR_BTNFACE);
  HDC dc=item.hDC;
  const int saved=SaveDC(dc);
  SetDCBrushColor(dc,fill);
  FillRect(dc,&item.rcItem,reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  if(auto font=SendMessageW(item.hwndItem,WM_GETFONT,0,0))SelectObject(dc,reinterpret_cast<HFONT>(font));
  SetBkMode(dc,TRANSPARENT);
  SetTextColor(dc,dark?RGB(0xF2,0xF2,0xF2):GetSysColor(COLOR_BTNTEXT));
  RECT bounds=item.rcItem;
  DrawTextW(dc,label,-1,&bounds,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
  if(item.itemState&ODS_FOCUS){InflateRect(&bounds,-2,-2);DrawFocusRect(dc,&bounds);}
  RestoreDC(dc,saved);
  return true;
}
bool drawBarControl(const DRAWITEMSTRUCT* item){
  if(item && item->CtlType==ODT_TAB)return drawTabItem(*item);
  if(item && item->CtlType==ODT_COMBOBOX){drawCombo(*item);return true;}
  return drawPushToggle(item);
}
bool measureCombo(HWND parent,MEASUREITEMSTRUCT* item){
  if(!item || item->CtlType!=ODT_COMBOBOX)return false;
  item->itemHeight=amwin::scale(parent,24);
  return true;
}
// Panel implementations share this namespace; include their dependencies above.
#include "channel_panel.h"
#include "manager_panel.h"
#include "settings_panel.h"
#include "editor_panel.h"
constexpr UINT_PTR barHook=0x414d4241,focusHook=0x414d4246;
struct Bar {
  HWND parent=nullptr,list=nullptr,window=nullptr,status=nullptr,focus=nullptr;
  bool appliedDark=false;
  HFONT font=nullptr;DWORD selectionStart=0,selectionEnd=0;bool hasSelection=false,adjusting=false,paused=false,multichannel=false,ambisonicsAvailable=false;
  RECT base{},applied{};int height=0;bool hidden=false;Json state=Json::object();
  std::array<HWND,amcontract::control_count> controls{};std::array<HWND,amcontract::max_macros> presets{};
  std::array<std::wstring,amcontract::control_count> controlTips{};HWND tips=nullptr;
  std::vector<std::string> macroIds,targetIds,monitorIds;std::vector<std::wstring> presetLabels;
  int targetComboWidth=0,monitorComboWidth=0;
  ChannelPanel channels;ManagerPanel manager;SettingsPanel settings;EditorPanel editor;
  ~Bar(){detach();}
  bool insidePanel(HWND w) const {
    return amwin::inside(channels.window,w) || amwin::inside(manager.window,w) ||
      amwin::inside(settings.window,w) || amwin::inside(editor.window,w);
  }
  void remember(){
    HWND current=GetFocus();if(!amwin::inside(parent,current) || amwin::inside(window,current))return;
    focus=current;wchar_t cls[64]{};GetClassNameW(current,cls,64);hasSelection=_wcsicmp(cls,L"Edit")==0;
    if(hasSelection)SendMessageW(current,EM_GETSEL,reinterpret_cast<WPARAM>(&selectionStart),reinterpret_cast<LPARAM>(&selectionEnd));
  }
  void restoreFocus(){
    HWND root=GetAncestor(parent,GA_ROOT);if(GetForegroundWindow()!=root && GetActiveWindow()!=root)return;
    if(IsWindow(focus) && IsWindowVisible(focus) && amwin::inside(parent,focus)){
      SetFocus(focus);if(hasSelection)SendMessageW(focus,EM_SETSEL,selectionStart,selectionEnd);
    }else if(IsWindow(list))SetFocus(list);
  }
  static LRESULT CALLBACK controlProc(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR,DWORD_PTR ref){
    auto b=reinterpret_cast<Bar*>(ref);if(m==WM_LBUTTONDOWN)b->remember();
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,controlProc,focusHook);
    return DefSubclassProc(w,m,p,l);
  }
  static LRESULT CALLBACK listProc(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR,DWORD_PTR ref){
    auto b=reinterpret_cast<Bar*>(ref);LRESULT result=DefSubclassProc(w,m,p,l);
    if(m==WM_WINDOWPOSCHANGED && !b->adjusting && IsWindow(w)){
      RECT current=amwin::rect(w,b->parent);
      if(!EqualRect(&current,&b->applied)){b->base=current;b->reflow();}
    }
    if(m==WM_NCDESTROY){RemoveWindowSubclass(w,listProc,barHook);b->list=nullptr;}
    return result;
  }
  static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM p,LPARAM l){
    auto b=reinterpret_cast<Bar*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(m==WM_NCCREATE){b=static_cast<Bar*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(b));}
    if(b && m==WM_COMMAND){try{b->command(LOWORD(p),HIWORD(p));}catch(...){}return 0;}
    if(m==WM_ERASEBKGND)return dialogEraseBackground(w,p);
    if(m==WM_DRAWITEM && drawBarControl(reinterpret_cast<const DRAWITEMSTRUCT*>(l)))return TRUE;
    if(m==WM_MEASUREITEM && measureCombo(w,reinterpret_cast<MEASUREITEMSTRUCT*>(l)))return TRUE;
    if(m>=WM_CTLCOLORMSGBOX && m<=WM_CTLCOLORSTATIC)return dialogControlColor(w,m,p,l);
    return DefWindowProcW(w,m,p,l);
  }
  bool attach(HWND fileList){
    list=fileList;parent=GetParent(list);if(!parent)return false;base=applied=amwin::rect(list,parent);
    appliedDark=effectiveDarkMode();
    const auto cls=registerDialogClass(L"AuditionMacroBar",proc);
    HINSTANCE instance=amwin::module();
    window=CreateWindowExW(WS_EX_CONTROLPARENT,cls,L"SoundPrep",WS_CHILD|WS_CLIPCHILDREN,0,0,0,0,parent,nullptr,instance,this);if(!window)return false;
    font=CreateFontW(-amwin::scale(parent,12),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    for(int i=0;i<amcontract::control_count;++i){const auto &spec=amcontract::controls[i];bool combo=spec.kind==amcontract::ControlKind::popup;
      const bool toggle=spec.kind==amcontract::ControlKind::toggle;
      DWORD style=WS_CHILD|WS_VISIBLE|WS_TABSTOP|(combo?CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL:(toggle?pushToggleStyle():BS_PUSHBUTTON));
      controls[i]=CreateWindowExW(0,combo?L"COMBOBOX":L"BUTTON",amwin::wide(spec.title).c_str(),style,0,0,1,1,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(100+i)),instance,nullptr);
      if(toggle)preparePushToggle(controls[i]);
      if(combo)SetWindowSubclass(controls[i],comboFaceProc,1,0);
      SendMessageW(controls[i],WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SetWindowSubclass(controls[i],controlProc,focusHook,reinterpret_cast<DWORD_PTR>(this));
    }
    tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,window,nullptr,instance,nullptr);
    SendMessageW(tips,TTM_SETMAXTIPWIDTH,0,400);
    for(int i=0;i<amcontract::control_count;++i){
      controlTips[i]=amwin::wide(amcontract::controls[i].tooltip);
      TOOLINFOW tip{sizeof(tip)};tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=window;tip.uId=reinterpret_cast<UINT_PTR>(controls[i]);
      tip.lpszText=controlTips[i].data();SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));
    }
    for(std::size_t i=0;i<amcontract::max_macros;++i){
      presets[i]=CreateWindowExW(0,L"BUTTON",L"",WS_CHILD|WS_TABSTOP|pushToggleStyle(),0,0,1,1,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(200+i)),instance,nullptr);
      preparePushToggle(presets[i]);
      SendMessageW(presets[i],WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);SetWindowSubclass(presets[i],controlProc,focusHook,reinterpret_cast<DWORD_PTR>(this));
      TOOLINFOW tool{sizeof(tool)};tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tool.hwnd=window;tool.uId=reinterpret_cast<UINT_PTR>(presets[i]);tool.lpszText=const_cast<wchar_t*>(L"");SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
    status=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFTNOWORDWRAP|SS_NOPREFIX,0,0,1,1,window,nullptr,instance,nullptr);SendMessageW(status,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
    if(appliedDark)applyDarkTheme(window,tips);
    if(!SetWindowSubclass(list,listProc,barHook,reinterpret_cast<DWORD_PTR>(this)))return false;
    remember();reflow();return true;
  }
  int measureText(HWND control,const std::wstring& text){
    HDC dc=GetDC(control);
    if(!dc)return 0;
    HGDIOBJ oldFont=SelectObject(dc,font);
    SIZE size{};
    GetTextExtentPoint32W(dc,text.c_str(),static_cast<int>(text.size()),&size);
    SelectObject(dc,oldFont);
    ReleaseDC(control,dc);
    return size.cx;
  }
  void reflow(){
    if(!IsWindow(list) || adjusting)return;adjusting=true;
    int s=static_cast<int>(GetDpiForWindow(parent));auto px=[s](int v){return MulDiv(v,s,96);};
    int width=base.right-base.left,bh=base.bottom-base.top;int logical=MulDiv(width,96,s);
    bool compact=width<px(amcontract::compact_width) || bh<px(amcontract::compact_height),minimal=bh<px(amcontract::minimal_height);
    auto unavailable=[this](int i) {
      return (i==amcontract::downmix && !multichannel) || (i==amcontract::ambisonics && !ambisonicsAvailable);
    };
    auto controlWidth=[this,compact](int i){
      if(compact)return amcontract::controls[i].compact_width;
      if(i==amcontract::target && targetComboWidth)return targetComboWidth;
      if(i==amcontract::monitor && monitorComboWidth)return monitorComboWidth;
      return amcontract::controls[i].width;
    };
    int rows=1,x=3;
    for(int i=1;i<amcontract::control_count;++i){if(unavailable(i))continue;int cw=controlWidth(i);if(!cw)continue;if(x+cw>logical-3){++rows;x=3;}x+=cw+3;}
    height=px(minimal?30:28+rows*26+(compact?0:18));hidden=width<px(amcontract::min_width) || bh<height+px(amcontract::min_list_height);
    if(hidden){ShowWindow(window,SW_HIDE);applied=base;SetWindowPos(list,nullptr,base.left,base.top,width,bh,SWP_NOZORDER|SWP_NOACTIVATE);adjusting=false;return;}
    SetWindowPos(window,nullptr,base.left,base.top,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    applied=base;applied.top+=height;SetWindowPos(list,nullptr,applied.left,applied.top,width,bh-height,SWP_NOZORDER|SWP_NOACTIVATE);
    const int count=1+static_cast<int>(macroIds.size()),reserved=minimal?84:6;
    auto presetWidth=[this,s](HWND button,const std::wstring& label){
      return std::clamp(MulDiv(measureText(button,label),96,s)+20,48,156);
    };
    std::array<int,1+amcontract::max_macros> widths{};
    widths[0]=presetWidth(controls[amcontract::raw],amwin::wide(amcontract::controls[amcontract::raw].title));
    int needed=widths[0]+(count-1)*3;
    for(std::size_t i=0;i<macroIds.size();++i){
      widths[i+1]=presetWidth(presets[i],presetLabels[i]);
      needed+=widths[i+1];
    }
    const bool fits=needed<=logical-reserved;
    const int gap=px(3),equalWidth=std::min(px(156),(width-px(reserved)-(count-1)*gap)/count);
    ShowWindow(controls[amcontract::raw],SW_SHOWNOACTIVATE);
    SetWindowPos(controls[amcontract::raw],nullptr,px(3),px(2),fits?px(widths[0]):equalWidth,px(24),SWP_NOZORDER|SWP_NOACTIVATE);
    int presetX=3+widths[0]+3;
    for(std::size_t i=0;i<amcontract::max_macros;++i){bool visible=i<macroIds.size();ShowWindow(presets[i],visible?SW_SHOWNOACTIVATE:SW_HIDE);if(!visible)continue;
      auto label=presetLabels[i];
      if(!fits && equalWidth<px(64)){
        std::size_t end=0;
        for(int chars=0;chars<3 && end<label.size();++chars){
          end+=IS_SURROGATE_PAIR(label[end],label[end+1])?2:1;
        }
        label.resize(end);
      }
      SetWindowTextW(presets[i],label.c_str());
      int left=fits?px(presetX):px(3)+static_cast<int>(i+1)*(equalWidth+gap);
      SetWindowPos(presets[i],nullptr,left,px(2),fits?px(widths[i+1]):equalWidth,px(24),SWP_NOZORDER|SWP_NOACTIVATE);
      presetX+=widths[i+1]+3;
    }
    for(int i=1;i<amcontract::control_count;++i)if(amcontract::controls[i].kind!=amcontract::ControlKind::popup)
      amwin::text(controls[i],compact?amcontract::controls[i].compact_title:amcontract::controls[i].title);
    x=minimal?logical-78:3;int y=minimal?2:28;
    for(int i=1;i<amcontract::control_count;++i){
      bool hide=unavailable(i) || (minimal?!amcontract::controls[i].minimal:(compact && !amcontract::controls[i].compact_width));ShowWindow(controls[i],hide?SW_HIDE:SW_SHOWNOACTIVATE);if(hide)continue;
      int toolWidth=controlWidth(i);const auto &spec=amcontract::controls[i];bool combo=spec.kind==amcontract::ControlKind::popup;
      if(!minimal && x+toolWidth>logical-3){x=3;y+=26;}
      SetWindowPos(controls[i],nullptr,px(x),px(y),px(toolWidth),px(combo?300:24),SWP_NOZORDER|SWP_NOACTIVATE);x+=toolWidth+3;
      if(combo){
        // Windows adds its frame to the measured selection field. Fit the
        // closed control to the toolbar row while keeping the list rows at 24.
        RECT face{};
        GetWindowRect(controls[i],&face);
        const int excess=face.bottom-face.top-px(24);
        if(excess>0){
          const auto field=SendMessageW(controls[i],CB_GETITEMHEIGHT,static_cast<WPARAM>(-1),0);
          if(field>excess)SendMessageW(controls[i],CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),field-excess);
        }
      }
    }
    ShowWindow(status,compact?SW_HIDE:SW_SHOWNOACTIVATE);SetWindowPos(status,nullptr,px(6),height-px(18),std::max(0,width-px(12)),px(16),SWP_NOZORDER|SWP_NOACTIVATE);
    channels.position();manager.position();adjusting=false;
  }
  void fill(int index,const std::vector<std::pair<std::string,std::string>>& values,const std::string& selected,std::vector<std::string>& ids){
    HWND combo=controls[index];
    SendMessageW(combo,CB_RESETCONTENT,0,0);ids.clear();int selection=0,widest=0;
    for(const auto& pair:values){
      if(pair.first==selected)selection=static_cast<int>(ids.size());
      ids.push_back(pair.first);
      auto label=amwin::wide(pair.second);
      SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
      widest=std::max(widest,measureText(combo,label));
    }
    SendMessageW(combo,CB_SETCURSEL,selection,0);
    int width=std::clamp(MulDiv(widest,96,GetDpiForWindow(parent))+36,96,210);
    int& storedWidth=index==amcontract::target?targetComboWidth:monitorComboWidth;
    if(width!=storedWidth){
      storedWidth=width;
      if(IsWindow(window))reflow();
    }
  }
  void update(const Json& next){
    const bool dark=effectiveDarkMode();
    if(dark!=appliedDark){
      appliedDark=dark;
      if(dark)applyDarkTheme(window,tips);else applyLightTheme(window,tips);
    }
    paused=next.at("paused").get<bool>();
    bool layoutChanged=multichannel!=next.value("multichannel",false) || ambisonicsAvailable!=next.value("ambisonics_available",false);
    multichannel=next.value("multichannel",false);ambisonicsAvailable=next.value("ambisonics_available",false);
    if(!state.contains("macros") || state["macros"]!=next["macros"]){
      macroIds.clear();presetLabels.clear();
      for(const auto& m:next["macros"]){macroIds.push_back(m.at("id"));presetLabels.push_back(amwin::wide(m.at("label")));}
      for(size_t i=0;i<macroIds.size();++i){
        TOOLINFOW tool{sizeof(tool)};tool.hwnd=window;tool.uId=reinterpret_cast<UINT_PTR>(presets[i]);tool.lpszText=presetLabels[i].data();SendMessageW(tips,TTM_UPDATETIPTEXTW,0,reinterpret_cast<LPARAM>(&tool));
      }
      layoutChanged=true;
    }
    if(layoutChanged)reflow();
    for(size_t i=0;i<macroIds.size();++i){EnableWindow(presets[i],!paused);SendMessageW(presets[i],BM_SETCHECK,next["active"]==macroIds[i]?BST_CHECKED:BST_UNCHECKED,0);}
    for(int i=0;i<amcontract::control_count;++i)if(amcontract::controls[i].kind==amcontract::ControlKind::toggle) {
      bool checked=i==amcontract::raw?next["active"]=="raw":next.value(amcontract::controls[i].command,false);
      SendMessageW(controls[i],BM_SETCHECK,checked?BST_CHECKED:BST_UNCHECKED,0);
    }
    auto number=[](double n){char value[32];std::snprintf(value,sizeof(value),"%.1f",n);return std::string(value);};
    if(!state.contains("target") || state["target"]!=next["target"] || state.value("target_label",std::string{})!=next.value("target_label",std::string{})){
      std::vector<std::pair<std::string,std::string>> values;auto chosen=number(next.at("target"));
      if(next.contains("target_label"))values.emplace_back(chosen,next.at("target_label").get<std::string>());
      else{
        for(double n:amcontract::target_options)values.emplace_back(number(n),"Norm "+number(n)+" LUFS");
        if(std::none_of(values.begin(),values.end(),[&](const auto& v){return v.first==chosen;}))values.emplace_back(chosen,"Norm "+chosen+" LUFS");
      }
      values.emplace_back("custom","Custom...");
      fill(amcontract::target,values,chosen,targetIds);
    }
    if(!state.contains("monitor") || state["monitor"]!=next["monitor"]){std::vector<std::pair<std::string,std::string>> values;for(double n:amcontract::monitor_options)values.emplace_back(number(n),"Monitor "+number(n)+" dB");auto chosen=number(next.at("monitor"));if(std::none_of(values.begin(),values.end(),[&](const auto& v){return v.first==chosen;}))values.emplace_back(chosen,"Monitor "+chosen+" dB");fill(amcontract::monitor,values,chosen,monitorIds);}
    for(int i=0;i<amcontract::control_count;++i)EnableWindow(controls[i],!paused || i==amcontract::quit);amwin::text(status,next.at("status"));state=next;
    bool channelWasOpen=channels.window!=nullptr;
    HWND channelAnchor=IsWindowVisible(controls[amcontract::channels])?controls[amcontract::channels]:controls[amcontract::edit];
    channels.update(next.value("channels",Json::object()),paused,channelAnchor,font);
    settings.update(next.value("settings",Json::object()),paused,controls[amcontract::edit]);
    editor.update(next.value("editor",Json::object()),paused,controls[amcontract::edit]);
    manager.update(next.value("manager",Json::object()),paused,controls[amcontract::edit],font);
    if(channelWasOpen && !channels.window)restoreFocus();

  }
  void command(int id,int code){
    const bool raw=id==100+amcontract::raw;
    if(raw || (id>=200 && id<200+static_cast<int>(macroIds.size()))){
      if(paused || code!=BN_CLICKED)return;
      int index=id-200;HWND selected=raw?controls[amcontract::raw]:presets[index];
      if(SendMessageW(selected,BM_GETCHECK,0,0)!=BST_CHECKED){
        SendMessageW(controls[amcontract::raw],BM_SETCHECK,raw?BST_CHECKED:BST_UNCHECKED,0);
        for(size_t i=0;i<macroIds.size();++i)SendMessageW(presets[i],BM_SETCHECK,presets[i]==selected?BST_CHECKED:BST_UNCHECKED,0);
        if(raw)amwin::text(status,state.value("status",""));
        else SetWindowTextW(status,(L"Loading "+presetLabels[index]+L"…").c_str());
        flushPresetPaint(window);
      }
      enqueue(raw?"raw":"macro:"+macroIds[index]);restoreFocus();return;
    }
    int i=id-100;if(i<0 || i>=amcontract::control_count || (paused && i!=amcontract::quit))return;
    if(code==CBN_DROPDOWN && amcontract::controls[i].kind==amcontract::ControlKind::popup){
      themeComboDropdown(controls[i]);
      return;
    }
    if(i==amcontract::target || i==amcontract::monitor){if(code!=CBN_SELCHANGE)return;int selected=static_cast<int>(SendMessageW(controls[i],CB_GETCURSEL,0,0));auto& ids=i==amcontract::target?targetIds:monitorIds;if(selected<0 || selected>=static_cast<int>(ids.size()))return;
        enqueue(std::string(amcontract::controls[i].command)+":"+ids[selected]);
        if(i==amcontract::target && ids[selected]=="custom") {
          // Opening the editor does not change the target. Keep its current
          // numeric value visible, including when the user cancels the editor.
          char chosen[32];std::snprintf(chosen,sizeof(chosen),"%.1f",state.at("target").get<double>());
          auto current=std::find(ids.begin(),ids.end(),chosen);
          SendMessageW(controls[i],CB_SETCURSEL,current==ids.end()?0:current-ids.begin(),0);
        }
    }else if(code==BN_CLICKED){enqueue(amcontract::controls[i].command);}
    restoreFocus();
  }
  void detach(){
    channels.close(false);manager.close(false);settings.close(false);editor.close(false);
    if(IsWindow(list)){RemoveWindowSubclass(list,listProc,barHook);RECT current=amwin::rect(list,parent);if(EqualRect(&current,&applied))SetWindowPos(list,nullptr,base.left,base.top,base.right-base.left,base.bottom-base.top,SWP_NOZORDER|SWP_NOACTIVATE);}
    if(IsWindow(window))DestroyWindow(window);window=list=parent=nullptr;if(font)DeleteObject(font);font=nullptr;
  }
};
std::unique_ptr<Bar> bar;
// Public REAPER SDK accelerator_register_t layout. Scope routing to our popup;
// ME's own list, search field and waveform retain their normal shortcuts.
struct Accelerator {int(*translate)(MSG*,Accelerator*);bool local;void* user;};
int keyboard(MSG* message,Accelerator*){
  return message && bar && bar->insidePanel(message->hwnd)?-1:0;
}
int hwndInfo(HWND window,INT_PTR kind){
  if(kind!=0 || !bar || !bar->insidePanel(window))return 0;
  wchar_t cls[32]{};GetClassNameW(window,cls,32);return _wcsicmp(cls,L"Edit")==0?1:-1;
}
Accelerator accelerator{keyboard,true,nullptr};
bool keyboardRegistered=false;
}
extern "C" void AMBarRegisterTheme(void*(*lookup)(const char*)){
  isDarkMode=lookup?reinterpret_cast<decltype(isDarkMode)>(lookup("IsDarkMode")):nullptr;
}
#ifndef AM_EMBEDDED_BAR
void AMBarSetOsDarkModeForTest(bool (*probe)()){osDarkMode=probe;}
#endif
extern "C" void AMBarKeyboardRegister(int(*reg)(const char*,void*),bool enable){
  if(!reg || enable==keyboardRegistered)return;
  reg(enable?"accelerator":"-accelerator",&accelerator);
  reg(enable?"hwnd_info":"-hwnd_info",reinterpret_cast<void*>(hwndInfo));
  keyboardRegistered=enable;
}
extern "C" bool AMBarAttach(void*,void* files){
  HWND list=static_cast<HWND>(files);if(!IsWindow(list))return false;
  if(bar && bar->list==list && IsWindow(bar->window))return true;
  try{bar.reset();events.clear();auto candidate=std::make_unique<Bar>();if(!candidate->attach(list))return false;bar=std::move(candidate);return true;}catch(...){return false;}
}
extern "C" bool AMBarSetState(const char* text){
  try{if(!bar || !text || std::strlen(text)>amcontract::max_json_bytes)return false;auto state=Json::parse(text);
    if(!amcontract::valid_bar_state(AMWinValue{&state}))return false;
    bar->update(state);return true;
  }catch(...){return false;}
}
extern "C" const char* AMBarPoll(){static std::string result;result.clear();if(!events.empty()){result=std::move(events.front());events.pop_front();}return result.c_str();}
extern "C" bool AMBarPending(){return !events.empty();}
extern "C" void AMBarDetach(){bar.reset();events.clear();}
extern "C" const char* AMBarGeometry(){
  static std::string result;result="{}";
  if(bar && IsWindow(bar->list)){RECT actual=amwin::rect(bar->list,bar->parent);result=Json{{"attached",true},{"same_window",GetParent(bar->window)==GetParent(bar->list)},{"hidden",bar->hidden},{"height",bar->height},{"width",bar->base.right-bar->base.left},{"base_height",bar->base.bottom-bar->base.top},{"list_height",actual.bottom-actual.top},
    {"microphones_open",bar->channels.window!=nullptr},{"manager_open",bar->manager.window!=nullptr},{"settings_open",bar->settings.window!=nullptr},{"editor_open",bar->editor.window!=nullptr},{"downmix_visible",IsWindowVisible(bar->controls[amcontract::downmix])!=FALSE},{"downmix",SendMessageW(bar->controls[amcontract::downmix],BM_GETCHECK,0,0)==BST_CHECKED},
    {"control_count",amcontract::control_count+bar->macroIds.size()}}.dump();}return result.c_str();
}
