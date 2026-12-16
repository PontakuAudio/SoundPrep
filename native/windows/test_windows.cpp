// Owned Win32 controls and fake REAPER APIs. No user REAPER is controlled.
#include "common.h"
#include "../test_bar_contract.h"
#include "../contract.h"
#include <shlobj.h>
#include <uxtheme.h>
#include "drop.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
extern "C" bool AMBarAttach(void*,void*);
extern "C" bool AMBarSetState(const char*);
extern "C" const char* AMBarPoll();
extern "C" const char* AMBarGeometry();
extern "C" void AMBarDetach();
extern "C" void AMBarRegisterTheme(void*(*)(const char*));
void AMBarSetOsDarkModeForTest(bool (*probe)());
extern "C" void AMBarKeyboardRegister(int(*)(const char*,void*),bool);
extern "C" void AMSearchRegister(int(*)(const char*,void*),void*(*)(const char*));
extern "C" void AMWinSearchDetach();
extern "C" void AMPlatformRegister(int(*)(const char*,void*),void*(*)(const char*));
namespace test {
using Json=amwin::Json;
HWND root;std::map<std::string,void*> apis;
std::vector<std::unique_ptr<int>> items;int changes=0,nativeDrops=0,processed=0,captures=0,undoBlocks=0;bool reject=false;std::string undoLabel;size_t beforeUndo=0;
bool modalInsert=false,dialogMovesPointer=false;double selectionStart=.2,selectionEnd=.7;
std::map<int,int> displayOptions{{42026,1},{42091,1},{42134,0}};
std::vector<std::wstring> canonicalRows;
int registerApi(const char* name,void* value){apis[name]=value;return 1;}
void* get(const char* name){
#define API(n,fn) if(std::string(name)==n)return reinterpret_cast<void*>(fn)
  API("GetMainHwnd",+[]()->HWND{return root;});
  API("EnumProjects",+[](int,char*,int)->void*{return &root;});
  API("Main_OnCommandEx",+[](int,int,void*){auto ctx=Json::parse(AMDropContext());if(ctx["phase"]=="prepare" || ctx["phase"]=="capture"){if(ctx["phase"]=="capture")++captures;AMDropResult(!reject);}else if(ctx["phase"]=="prepare_captured"){
    assert(ctx["preview"]["start"]==.2 && ctx["preview"]["end"]==.7);AMDropResult(!reject);
  }else if(ctx["phase"]=="finish"){assert(ctx["items"].size()==ctx["paths"].size());++processed;AMDropResult(true);}});
  API("CountMediaItems",+[](void*){return static_cast<int>(items.size());});
  API("GetMediaItem",+[](void*,int i)->void*{return items.at(i).get();});
  API("GetSetMediaItemInfo_String",+[](void* item,const char*,char* out,bool){std::snprintf(out,128,"item-%d",*static_cast<int*>(item));return true;});
  API("Undo_BeginBlock2",+[](void*){beforeUndo=items.size();++undoBlocks;});
  API("Undo_EndBlock2",+[](void*,const char* label,int){undoLabel=label;});
  API("Undo_CanUndo2",+[](void*)->const char*{return undoLabel.c_str();});
  API("Undo_DoUndo2",+[](void*){items.resize(beforeUndo);return 1;});
  API("GetProjectStateChangeCount",+[](void*){return changes;});
  API("GetToggleCommandStateEx",+[](int,int id){return displayOptions.at(id);});
  API("MediaExplorerGetLastPlayedFileInfo",+[](char* path,int size,int* mode,double* a,double* b,double*,double*,double*,double*,char*,int){std::snprintf(path,size,"C:\\素材\\slam.wav");*mode=256;*a=selectionStart;*b=selectionEnd;return true;});
#undef API
  return nullptr;
}
LRESULT CALLBACK native(HWND w,UINT m,WPARAM p,LPARAM l){
  if(m==WM_COMMAND && displayOptions.count(LOWORD(p))){
    int id=LOWORD(p);displayOptions[id]=1-displayOptions[id];
    if(displayOptions[id] && (id==42026 || id==42134))displayOptions[id==42026?42134:42026]=0;
    HWND list=GetDlgItem(w,1001);
    for(size_t i=0;i<canonicalRows.size();++i){
      auto text=canonicalRows[i];
      if(!displayOptions[42026])text=text.substr(text.find_last_of(L"/\\")+1);
      if(!displayOptions[42091])text=text.substr(0,text.find_last_of(L'.'));
      ListView_SetItemText(list,static_cast<int>(i),0,text.data());
    }
    return 0;
  }
  if(m==WM_LBUTTONDOWN && modalInsert){
    SendMessageW(w,WM_CANCELMODE,0,0); // Nested drag-loop cancellation notification must not discard the snapshot.
    if(dialogMovesPointer){MSG release{};release.message=WM_LBUTTONUP;GetCursorPos(&release.pt);dragMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&release));SetCursorPos(0,0);}
    items.push_back(std::make_unique<int>(++changes));selectionStart=0;selectionEnd=1;return 0;
  }
  if(m==WM_DROPFILES){auto h=reinterpret_cast<HDROP>(p);UINT count=DragQueryFileW(h,0xffffffff,nullptr,0);for(UINT i=0;i<count;++i)items.push_back(std::make_unique<int>(++changes));++nativeDrops;DragFinish(h);return 0;}
  return DefWindowProcW(w,m,p,l);
}
HWND create(const wchar_t* cls,int x,int y,int width,int height,HWND parent=nullptr,int id=0){
  WNDCLASSW wc{};wc.lpszClassName=cls;wc.lpfnWndProc=native;wc.hInstance=amwin::module();RegisterClassW(&wc);
  return CreateWindowExW(0,cls,L"SoundPrep test fixture",(parent?WS_CHILD:WS_OVERLAPPEDWINDOW)|WS_VISIBLE,x,y,width,height,parent,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),wc.hInstance,nullptr);
}
HDROP payload(){
  const std::wstring path=L"C:\\素材\\slam.wav";size_t size=sizeof(DROPFILES)+(path.size()+2)*sizeof(wchar_t);HGLOBAL h=GlobalAlloc(GHND,size);assert(h);auto* data=static_cast<DROPFILES*>(GlobalLock(h));data->pFiles=sizeof(DROPFILES);data->fWide=TRUE;data->pt={20,20};std::memcpy(reinterpret_cast<char*>(data)+sizeof(DROPFILES),path.c_str(),(path.size()+1)*sizeof(wchar_t));GlobalUnlock(h);return reinterpret_cast<HDROP>(h);
}
// Model ListView's button-down loop: selection changes inside the default
// handler, then queued motion and a synchronous drop arrive without another
// WM_MOUSEMOVE passing through the source subclass.
bool modalList=false,postListDrop=false;
LRESULT CALLBACK listNative(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR,DWORD_PTR target){
  if(m==WM_LBUTTONDOWN && modalList){
    ListView_SetItemState(w,-1,0,LVIS_SELECTED);
    ListView_SetItemState(w,1,LVIS_SELECTED,LVIS_SELECTED);
    MSG move{};move.message=WM_MOUSEMOVE;move.pt={20,20};ClientToScreen(reinterpret_cast<HWND>(target),&move.pt);
    dragMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&move));
    if(postListDrop)PostMessageW(reinterpret_cast<HWND>(target),WM_DROPFILES,reinterpret_cast<WPARAM>(payload()),0);
    else SendMessageW(reinterpret_cast<HWND>(target),WM_DROPFILES,reinterpret_cast<WPARAM>(payload()),0);
    return 0;
  }
  return DefSubclassProc(w,m,p,l);
}
HWND panelWindow(){HWND result=nullptr;EnumThreadWindows(GetCurrentThreadId(),+[](HWND w,LPARAM p)->BOOL{wchar_t cls[128]{};GetClassNameW(w,cls,128);if(std::wstring(cls)==L"AuditionMacroSearch"){*reinterpret_cast<HWND*>(p)=w;return FALSE;}return TRUE;},reinterpret_cast<LPARAM>(&result));return result;}
HWND findChild(HWND parent,const wchar_t* className,int id,const wchar_t* expectedText=nullptr){
  struct Match {
    const wchar_t* className;
    int id;
    const wchar_t* expectedText;
    HWND window=nullptr;
  } query{className,id,expectedText};
  EnumChildWindows(parent,+[](HWND child,LPARAM param)->BOOL{
    auto& match=*reinterpret_cast<Match*>(param);
    wchar_t childClass[32]{};
    if(!GetClassNameW(child,childClass,32) || lstrcmpiW(childClass,match.className)!=0 ||
       GetDlgCtrlID(child)!=match.id || (match.expectedText && amwin::text(child)!=match.expectedText))return TRUE;
    match.window=child;
    return FALSE;
  },reinterpret_cast<LPARAM>(&query));
  return query.window;
}
void checkControlColor(HWND parent,HWND child,UINT message){
  assert(child);
  HDC dc=GetDC(parent);assert(dc);
  const auto dcParam=reinterpret_cast<WPARAM>(dc);
  const auto childParam=reinterpret_cast<LPARAM>(child);
  SetBkMode(dc,OPAQUE);
  const int saved=SaveDC(dc);assert(saved);
  const auto defaultBrush=DefWindowProcW(parent,message,dcParam,childParam);
  const auto defaultText=GetTextColor(dc);
  const auto defaultMode=GetBkMode(dc);
  assert(RestoreDC(dc,saved));
  const auto brush=SendMessageW(parent,message,dcParam,childParam);
  const bool dialogSurface=message!=WM_CTLCOLOREDIT;
  const auto faceBrush=reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
  assert(brush==(dialogSurface?faceBrush:defaultBrush));
  assert(GetBkMode(dc)==(dialogSurface?TRANSPARENT:defaultMode) && GetTextColor(dc)==defaultText);
  ReleaseDC(parent,dc);
}
void checkEraseBackground(HWND window,COLORREF expected){
  assert(window);
  HDC screen=GetDC(window);assert(screen);
  HDC dc=CreateCompatibleDC(screen);
  HBITMAP bitmap=CreateCompatibleBitmap(screen,1,1);
  ReleaseDC(window,screen);
  assert(dc && bitmap);
  HGDIOBJ oldBitmap=SelectObject(dc,bitmap);assert(oldBitmap);
  assert(PatBlt(dc,0,0,1,1,expected==RGB(0,0,0)?WHITENESS:BLACKNESS));
  assert(SendMessageW(window,WM_ERASEBKGND,reinterpret_cast<WPARAM>(dc),0)==1);
  assert(GetPixel(dc,0,0)==expected);
  SelectObject(dc,oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}
void checkDarkControlColor(HWND parent,HWND child,UINT message,COLORREF text){
  assert(parent && child);
  HDC dc=GetDC(parent);assert(dc);
  const auto brush=SendMessageW(parent,message,reinterpret_cast<WPARAM>(dc),reinterpret_cast<LPARAM>(child));
  LOGBRUSH surface{};
  assert(GetObjectW(reinterpret_cast<HBRUSH>(brush),sizeof(surface),&surface)==sizeof(surface));
  assert(surface.lbColor==RGB(0x2B,0x2B,0x2B) && GetBkColor(dc)==surface.lbColor && GetTextColor(dc)==text);
  ReleaseDC(parent,dc);
}
void checkPushToggle(HWND parent,int id,LRESULT checked,COLORREF expectedText=GetSysColor(COLOR_BTNTEXT)){
  HWND button=GetDlgItem(parent,id);
  assert(button && (GetWindowLongPtrW(button,GWL_STYLE)&BS_TYPEMASK)==BS_OWNERDRAW);
  assert(SendMessageW(button,BM_GETCHECK,0,0)==checked);
  DRAWITEMSTRUCT item{};
  item.CtlType=ODT_BUTTON;item.CtlID=id;item.itemAction=ODA_DRAWENTIRE;item.hwndItem=button;
  // Record the selected text color because the owner-draw handler restores the DC.
  item.hDC=CreateEnhMetaFileW(nullptr,nullptr,nullptr,nullptr);
  assert(item.hDC && GetClientRect(button,&item.rcItem));
  SetTextColor(item.hDC,expectedText^RGB(255,255,255));
  assert(SendMessageW(parent,WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item))==TRUE);
  HENHMETAFILE drawing=CloseEnhMetaFile(item.hDC);assert(drawing);
  COLORREF text=CLR_INVALID;
  assert(EnumEnhMetaFile(nullptr,drawing,+[](HDC,HANDLETABLE*,const ENHMETARECORD* record,int,LPARAM data)->int{
    if(record->iType==EMR_SETTEXTCOLOR)
      *reinterpret_cast<COLORREF*>(data)=reinterpret_cast<const EMRSETTEXTCOLOR*>(record)->crColor;
    return TRUE;
  },&text,nullptr));
  assert(text==expectedText);
  DeleteEnhMetaFile(drawing);
}
void checkPushToggleFace(HWND parent,int id,bool dark){
  HWND button=GetDlgItem(parent,id);assert(button);
  DRAWITEMSTRUCT item{};
  item.CtlType=ODT_BUTTON;item.CtlID=id;item.itemAction=ODA_DRAWENTIRE;item.hwndItem=button;
  assert(GetClientRect(button,&item.rcItem));
  const int width=item.rcItem.right,height=item.rcItem.bottom;
  assert(width>0 && height>0);
  HDC screen=GetDC(button);assert(screen);
  item.hDC=CreateCompatibleDC(screen);
  HBITMAP bitmap=CreateCompatibleBitmap(screen,width,height);
  ReleaseDC(button,screen);
  assert(item.hDC && bitmap);
  HGDIOBJ oldBitmap=SelectObject(item.hDC,bitmap);assert(oldBitmap);
  assert(PatBlt(item.hDC,0,0,width,height,dark?WHITENESS:BLACKNESS));
  // Keep the centre pixel clear of label glyphs while sampling the face.
  const auto label=amwin::text(button);
  assert(SetWindowTextW(button,L""));
  assert(SendMessageW(parent,WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item))==TRUE);
  const COLORREF face=GetPixel(item.hDC,width/2,height/2);
  assert(SetWindowTextW(button,label.c_str()));
  assert(face!=CLR_INVALID);
  if(dark)assert(GetRValue(face)<0x80 && GetGValue(face)<0x80 && GetBValue(face)<0x80);
  else assert(GetRValue(face)>0xC0 && GetGValue(face)>0xC0 && GetBValue(face)>0xC0);
  SelectObject(item.hDC,oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(item.hDC);
}
void checkComboFace(HWND parent,int id,bool dark){
  HWND combo=GetDlgItem(parent,id);assert(combo);
  assert(GetWindowLongPtrW(combo,GWL_STYLE)&CBS_OWNERDRAWFIXED);
  DRAWITEMSTRUCT item{};
  item.CtlType=ODT_COMBOBOX;item.CtlID=id;item.itemID=static_cast<UINT>(-1);
  item.itemAction=ODA_DRAWENTIRE;item.hwndItem=combo;
  assert(GetClientRect(combo,&item.rcItem));
  item.rcItem.bottom=std::min(item.rcItem.bottom,24L);
  const int width=item.rcItem.right,height=item.rcItem.bottom;
  assert(width>20 && height>12);
  HDC screen=GetDC(combo);assert(screen);
  item.hDC=CreateCompatibleDC(screen);
  HBITMAP bitmap=CreateCompatibleBitmap(screen,width,24);
  ReleaseDC(combo,screen);
  assert(item.hDC && bitmap);
  HGDIOBJ oldBitmap=SelectObject(item.hDC,bitmap);assert(oldBitmap);
  const DWORD sentinel=dark?WHITENESS:BLACKNESS;
  assert(PatBlt(item.hDC,0,0,width,height,sentinel));
  assert(SendMessageW(parent,WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item))==TRUE);
  const COLORREF face=GetPixel(item.hDC,width-10,4); // Above the arrow.
  assert(face!=CLR_INVALID);
  if(dark)assert(GetRValue(face)<0x80 && GetGValue(face)<0x80 && GetBValue(face)<0x80);
  else assert(face==GetSysColor(COLOR_WINDOW));

  // Exercise the control's own paint path with a populated selection.
  assert(PatBlt(item.hDC,0,0,width,height,sentinel));
  SendMessageW(combo,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(item.hDC),PRF_CLIENT);
  assert(GetPixel(item.hDC,width-10,4)==face);

  item.itemID=0;
  item.rcItem.left=4; // Put (8,12) inside the six-pixel text inset.
  item.rcItem.bottom=24;
  assert(PatBlt(item.hDC,0,0,width,24,sentinel));
  assert(SendMessageW(parent,WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item))==TRUE);
  const COLORREF row=GetPixel(item.hDC,8,12);
  assert(row!=CLR_INVALID);
  if(dark)assert(GetRValue(row)<0x80 && GetGValue(row)<0x80 && GetBValue(row)<0x80);
  else assert(row==GetSysColor(COLOR_WINDOW));
  SelectObject(item.hDC,oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(item.hDC);
}
LRESULT CALLBACK observeThemeChange(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR,DWORD_PTR data){
  if(m==WM_THEMECHANGED)*reinterpret_cast<bool*>(data)=true;
  return DefSubclassProc(w,m,p,l);
}
int placedWidth(HWND control){
  RECT rect{};assert(GetWindowRect(control,&rect));
  return rect.right-rect.left;
}
void checkComboWidth(HWND combo){
  const int count=static_cast<int>(SendMessageW(combo,CB_GETCOUNT,0,0));assert(count>0);
  HDC dc=GetDC(combo);assert(dc);
  auto oldFont=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(combo,WM_GETFONT,0,0)));
  int widest=0;
  for(int i=0;i<count;++i){
    int length=static_cast<int>(SendMessageW(combo,CB_GETLBTEXTLEN,i,0));assert(length>=0);
    std::wstring label(length+1,L'\0');
    length=static_cast<int>(SendMessageW(combo,CB_GETLBTEXT,i,reinterpret_cast<LPARAM>(label.data())));assert(length>=0);
    SIZE size{};assert(GetTextExtentPoint32W(dc,label.data(),length,&size));
    widest=std::max(widest,static_cast<int>(size.cx));
  }
  SelectObject(dc,oldFont);ReleaseDC(combo,dc);
  const int expected=std::clamp(MulDiv(widest,96,GetDpiForWindow(combo))+36,96,210);
  assert(placedWidth(combo)==amwin::scale(combo,expected));
}
void checkTabItem(HWND parent,HWND tabs,int index,bool selected,bool dark){
  assert(tabs && (GetWindowLongPtrW(tabs,GWL_STYLE)&TCS_OWNERDRAWFIXED));
  assert((TabCtrl_GetCurSel(tabs)==index)==selected);
  DRAWITEMSTRUCT item{};
  item.CtlType=ODT_TAB;item.CtlID=GetDlgCtrlID(tabs);item.itemID=index;
  item.itemAction=ODA_DRAWENTIRE;item.hwndItem=tabs;
  assert(TabCtrl_GetItemRect(tabs,index,&item.rcItem));
  // Translate the tab's client rectangle into the item-sized bitmap.
  OffsetRect(&item.rcItem,-item.rcItem.left,-item.rcItem.top);
  const int width=item.rcItem.right,height=item.rcItem.bottom;
  assert(width>4 && height>0);
  HDC screen=GetDC(tabs);assert(screen);
  item.hDC=CreateCompatibleDC(screen);
  HBITMAP bitmap=CreateCompatibleBitmap(screen,width,height);
  ReleaseDC(tabs,screen);
  assert(item.hDC && bitmap);
  HGDIOBJ oldBitmap=SelectObject(item.hDC,bitmap);assert(oldBitmap);
  const COLORREF lightFace=GetSysColor(selected?COLOR_WINDOW:COLOR_BTNFACE);
  assert(PatBlt(item.hDC,0,0,width,height,(dark || lightFace==RGB(0,0,0))?WHITENESS:BLACKNESS));
  assert(SendMessageW(parent,WM_DRAWITEM,item.CtlID,reinterpret_cast<LPARAM>(&item))==TRUE);
  const COLORREF face=GetPixel(item.hDC,4,height/2);
  assert(face!=CLR_INVALID);
  if(dark)assert(GetRValue(face)<0x80 && GetGValue(face)<0x80 && GetBValue(face)<0x80);
  else assert(face==lightFace);
  SelectObject(item.hDC,oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(item.hDC);
}
void checkTabSurface(HWND tabs){
  assert(tabs && !GetWindowTheme(tabs));
  RECT client{},lastTab{};
  assert(GetClientRect(tabs,&client) && TabCtrl_GetItemRect(tabs,TabCtrl_GetItemCount(tabs)-1,&lastTab));
  assert(lastTab.right<client.right && lastTab.bottom<client.bottom);
  HDC screen=GetDC(tabs);assert(screen);
  HDC dc=CreateCompatibleDC(screen);
  HBITMAP bitmap=CreateCompatibleBitmap(screen,client.right,client.bottom);
  ReleaseDC(tabs,screen);
  assert(dc && bitmap);
  HGDIOBJ oldBitmap=SelectObject(dc,bitmap);assert(oldBitmap);
  const auto face=GetSysColor(COLOR_BTNFACE);
  assert(PatBlt(dc,0,0,client.right,client.bottom,face==RGB(0,0,0)?WHITENESS:BLACKNESS));
  // Win32 tabs expose no background-color query. Sample the unused strip and the page.
  SendMessageW(tabs,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_ERASEBKGND);
  assert(GetPixel(dc,(lastTab.right+client.right)/2,(lastTab.top+lastTab.bottom)/2)==face);
  assert(GetPixel(dc,client.right/2,(lastTab.bottom+client.bottom)/2)==face);
  SelectObject(dc,oldBitmap);
  DeleteObject(bitmap);
  DeleteDC(dc);
}
}
int main(){using namespace test;
  INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_WIN95_CLASSES};assert(InitCommonControlsEx(&cc));
  root=create(L"AMTestRoot",10,10,1280,900);assert(root);
  HWND list=CreateWindowExW(0,WC_LISTVIEWW,L"",WS_CHILD|WS_VISIBLE|LVS_REPORT,170,40,1000,500,root,reinterpret_cast<HMENU>(1001),amwin::module(),nullptr);assert(list);
  HWND search=CreateWindowExW(0,L"COMBOBOX",L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWN|WS_TABSTOP,200,5,250,200,root,reinterpret_cast<HMENU>(1015),amwin::module(),nullptr);assert(search);
  AMSearchRegister(registerApi,get);AMPlatformRegister(registerApi,get);AMBarRegisterTheme(get); // Host without IsDarkMode.
  static bool appsDark=false;
  AMBarSetOsDarkModeForTest(+[](){return appsDark;});
  auto read=reinterpret_cast<const char*(*)(void*)>(apis.at("API_AM_SearchRead"));auto write=reinterpret_cast<bool(*)(void*,const char*,const char*)>(apis.at("API_AM_SearchWrite"));
  SetWindowTextW(search,L"金属 slam");assert(Json::parse(read(root))["text"]=="金属 slam");
  assert(!write(root,"stale","lost") && write(root,"金属 slam","metal"));
  HWND edit=amwin::edit(root);assert(edit);SendMessageW(edit,WM_IME_STARTCOMPOSITION,0,0);assert(Json::parse(read(root))["composing"]==true);assert(!write(root,"metal","lost"));
  SendMessageW(edit,WM_IME_ENDCOMPOSITION,0,0);SendMessageW(edit,EM_SETSEL,4,5);assert(write(root,"metal","hit"));DWORD start=0,end=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));assert(start==3 && end==3);
  auto replace=reinterpret_cast<bool(*)(const char*,const char*)>(apis.at("API_AM_FileReplace"));
  auto equal=reinterpret_cast<bool(*)(const char*,const char*)>(apis.at("API_AM_PathEqual"));
  assert(equal("C:\\音\\Ä.WAV","c:/音/ä.wav") && !equal("C:/音/a.wav","D:/音/a.wav"));
  auto directory=std::filesystem::temp_directory_path()/std::filesystem::u8path("AM-test-素材-"+std::to_string(GetCurrentProcessId()));std::filesystem::create_directories(directory);
  auto old=directory/"old.json",next=directory/"next.json";std::ofstream(old)<<"old";std::ofstream(next)<<"new";assert(replace(next.u8string().c_str(),old.u8string().c_str()));std::string bytes;std::ifstream(old)>>bytes;assert(bytes=="new" && !std::filesystem::exists(next));std::filesystem::remove_all(directory);
  RECT original=amwin::rect(list,root);assert(AMBarAttach(root,list));assert(!AMBarSetState("[]"));
  test_bar_contract(AMBarSetState);
  Json state{{"active","raw"},{"macros",Json::array({{{"id","heavy"},{"label","Heavy"}}})},{"reverse",false},{"normalize",false},{"target",-14},{"monitor",-6},{"status","Ready"},{"paused",false},{"search",{{"open",false}}}};
  assert(AMBarSetState(state.dump().c_str()));auto geometry=Json::parse(AMBarGeometry());assert(geometry["same_window"]==true && geometry["base_height"].get<int>()==geometry["height"].get<int>()+geometry["list_height"].get<int>());
  auto invalidState=state;invalidState["paused"]=true;invalidState["macros"]=Json::array();invalidState["search"]["open"]=Json::array();
  assert(!AMBarSetState(invalidState.dump().c_str()));assert(Json::parse(AMBarGeometry())==geometry);
  HWND bar=FindWindowExW(root,nullptr,L"AuditionMacroBar",nullptr);assert(bar);SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::edit,BN_CLICKED),0);assert(std::string(AMBarPoll())=="edit");
  const auto lightFace=GetSysColor(COLOR_BTNFACE);
  checkEraseBackground(bar,lightFace);
  checkControlColor(bar,findChild(bar,L"Static",0),WM_CTLCOLORSTATIC);
  checkControlColor(bar,GetDlgItem(bar,100+amcontract::raw),WM_CTLCOLORBTN);
  checkPushToggle(bar,100+amcontract::raw,BST_CHECKED);
  checkPushToggle(bar,200,BST_UNCHECKED);
  checkPushToggleFace(bar,200,false);
  checkComboFace(bar,100+amcontract::target,false);
  assert(IsWindowEnabled(GetDlgItem(bar,100+amcontract::raw)) && IsWindowEnabled(GetDlgItem(bar,200)));
  assert(amwin::text(GetDlgItem(bar,100+amcontract::raw))==L"Raw" && amwin::text(GetDlgItem(bar,200))==L"Heavy");
  const int rawWidth=placedWidth(GetDlgItem(bar,100+amcontract::raw));
  const int heavyWidth=placedWidth(GetDlgItem(bar,200));
  assert(rawWidth<heavyWidth && heavyWidth<=amwin::scale(bar,156));
  SendMessageW(GetDlgItem(bar,200),BM_CLICK,0,0);assert(std::string(AMBarPoll())=="macro:heavy");
  checkPushToggle(bar,200,BST_CHECKED);checkPushToggle(bar,100+amcontract::raw,BST_UNCHECKED);
  assert(findChild(bar,L"Static",0,L"Loading Heavy…"));
  assert(AMBarSetState(state.dump().c_str()) && findChild(bar,L"Static",0,L"Ready"));
  checkPushToggle(bar,200,BST_UNCHECKED);checkPushToggle(bar,100+amcontract::raw,BST_CHECKED);
  HWND target=GetDlgItem(bar,100+amcontract::target);
  SendMessageW(target,CB_SETCURSEL,SendMessageW(target,CB_GETCOUNT,0,0)-1,0);
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::target,CBN_SELCHANGE),reinterpret_cast<LPARAM>(target));
  assert(std::string(AMBarPoll())=="target:custom");
  assert(SendMessageW(target,CB_GETCURSEL,0,0)==2); // Custom opens the editor; -14 remains active.
  HWND monitor=GetDlgItem(bar,100+amcontract::monitor);
  assert(amwin::text(target)==L"Norm -14.0 LUFS" && amwin::text(monitor)==L"Monitor -6.0 dB");
  checkComboWidth(target);
  checkComboWidth(monitor);
  assert(placedWidth(target)<amwin::scale(bar,210));
  state["target_label"]="Norm 36.00 sones";assert(AMBarSetState(state.dump().c_str()));
  assert(amwin::text(target)==L"Norm 36.00 sones" && SendMessageW(target,CB_GETCOUNT,0,0)==2);
  checkComboWidth(target);
  SendMessageW(target,CB_SETCURSEL,1,0);
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::target,CBN_SELCHANGE),reinterpret_cast<LPARAM>(target));
  assert(std::string(AMBarPoll())=="target:custom" && amwin::text(target)==L"Norm 36.00 sones");
  state["target_label"]="Norm 12.00 sones";assert(AMBarSetState(state.dump().c_str()));assert(amwin::text(target)==L"Norm 12.00 sones");
  state.erase("target_label");state["target"]=-15.5;state["monitor"]=-18.5;assert(AMBarSetState(state.dump().c_str()));
  assert(amwin::text(target)==L"Norm -15.5 LUFS" && amwin::text(monitor)==L"Monitor -18.5 dB");
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::target,CBN_SELCHANGE),reinterpret_cast<LPARAM>(target));
  assert(std::string(AMBarPoll())=="target:-15.5");
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::monitor,CBN_SELCHANGE),reinterpret_cast<LPARAM>(monitor));
  assert(std::string(AMBarPoll())=="monitor:-18.5");
  state["target"]=-14;state["monitor"]=-6;assert(AMBarSetState(state.dump().c_str()));
  state["search"]={{"open",true},{"revision",1},{"input","金属"},{"query","( metal OR metallic )"},{"mode","natural"},{"broad",false},{"can_restore",true},{"groups",Json::array({{{"label","金属"},{"query","metal"},{"enabled",true}}})}};
  // A late payload from the withdrawn feature must not recreate its UI.
  assert(AMBarSetState(state.dump().c_str()) && !panelWindow() && std::string(AMBarPoll()).empty());
  state.erase("search");assert(AMBarSetState(state.dump().c_str()));
  AMBarKeyboardRegister(registerApi,true);
  struct Accelerator {int(*translate)(MSG*,Accelerator*);bool local;void* user;};
  auto accel=static_cast<Accelerator*>(apis.at("accelerator"));
  auto info=reinterpret_cast<int(*)(HWND,INT_PTR)>(apis.at("hwnd_info"));
  MSG key{};key.hwnd=list;key.message=WM_KEYDOWN;key.wParam='R';
  assert(accel->local && accel->translate(&key,accel)==0 && info(list,0)==0);
  SendMessageW(GetDlgItem(bar,100+amcontract::channels),BM_CLICK,0,0);assert(std::string(AMBarPoll())=="channels");
  state["channels"]={{"open",true},{"source","/six.wav:6"},{"file","six.wav"},{"summary","Ch 1, 3, 5"},{"mix","Auto: Discrete"},
    {"items",Json::array({{{"channel",1},{"name","Boom & L"},{"selected",true}},{{"channel",2},{"name",""},{"selected",false}},{{"channel",3},{"name","風鈴 🎤"},{"selected",true}}})},
    {"previous",false},{"next",false},{"all",false},{"downmix",false},{"can_downmix",true},{"can_swap",false},{"enabled",true},{"playing",false},{"page","1–6 / 6"},{"notice",""}};
  assert(AMBarSetState(state.dump().c_str()));
  HWND microphones=FindWindowW(L"SoundPrepMicrophones",nullptr);assert(microphones && GetWindow(microphones,GW_OWNER)==root);
  const auto openChannels=state.at("channels");
  checkEraseBackground(microphones,lightFace);
  checkControlColor(microphones,findChild(microphones,L"Static",0,L"six.wav"),WM_CTLCOLORSTATIC);
  checkControlColor(microphones,GetDlgItem(microphones,2100),WM_CTLCOLORBTN);
  checkPushToggle(microphones,2100,BST_CHECKED);
  checkPushToggle(microphones,2202,BST_UNCHECKED);
  assert(amwin::text(GetDlgItem(microphones,2100))==L"Boom && L\nch 1" && amwin::text(GetDlgItem(microphones,2101))==L"2");
  assert(!IsWindowVisible(GetDlgItem(microphones,2103)) && !IsWindowEnabled(GetDlgItem(microphones,2203)));
  HWND modeButton=findChild(microphones,L"Button",2206,L"Auto: Discrete");assert(modeButton && IsWindowVisible(modeButton));
  BYTE keys[256]{};assert(GetKeyboardState(keys));const BYTE originalControl=keys[VK_CONTROL];
  keys[VK_CONTROL]=0;assert(SetKeyboardState(keys));
  SendMessageW(GetDlgItem(microphones,2102),BM_CLICK,0,0);auto channelEvent=std::string(AMBarPoll());
  assert(channelEvent.rfind("channels@",0)==0);auto micEvent=Json::parse(channelEvent.substr(9));
  assert(micEvent["op"]=="toggle" && micEvent["channel"]==3 && micEvent["source"]=="/six.wav:6");
  keys[VK_CONTROL]=0x80;assert(SetKeyboardState(keys));
  SendMessageW(GetDlgItem(microphones,2100),BM_CLICK,0,0);channelEvent=AMBarPoll();
  keys[VK_CONTROL]=originalControl;assert(SetKeyboardState(keys));
  assert(channelEvent.rfind("channels@",0)==0);micEvent=Json::parse(channelEvent.substr(9));
  assert(micEvent["op"]=="solo" && micEvent["channel"]==1 && micEvent["source"]=="/six.wav:6");
  assert(SendMessageW(GetDlgItem(microphones,2100),BM_GETCHECK,0,0)==BST_CHECKED);
  SendMessageW(modeButton,BM_CLICK,0,0);channelEvent=AMBarPoll();assert(channelEvent.rfind("channels@",0)==0);
  auto modeEvent=Json::parse(channelEvent.substr(9));assert(modeEvent["op"]=="mode" && modeEvent["source"]=="/six.wav:6");
  SendMessageW(microphones,WM_CLOSE,0,0);assert(std::string(AMBarPoll())=="channels:close");
  state["channels"]["open"]=false;assert(AMBarSetState(state.dump().c_str()));
  std::ifstream settingsFile("tests/native-settings-state.json");state["settings"]=Json::parse(settingsFile);
  assert(AMBarSetState(state.dump().c_str()));HWND settings=FindWindowW(L"SoundPrepAppSettings",nullptr);assert(settings && GetWindow(settings,GW_OWNER)==root);
  SendMessageW(settings,WM_ACTIVATE,WA_INACTIVE,0);assert(IsWindowVisible(settings));
  checkEraseBackground(settings,lightFace);
  HWND settingsHeading=findChild(settings,L"Static",0,L"App settings");
  assert(settingsHeading && "Missing App settings heading");
  checkControlColor(settings,settingsHeading,WM_CTLCOLORSTATIC);
  HWND loopButton=findChild(settings,L"Button",3101);
  assert(loopButton && "Missing Loop checkbox");
  checkControlColor(settings,loopButton,WM_CTLCOLORBTN);
  const auto cachePath=amwin::wide(state["settings"]["cache_path"]);
  HWND cacheEdit=findChild(settings,L"Edit",0,cachePath.c_str());
  assert(cacheEdit && "Missing cache edit with the expected cache_path text");
  assert(GetWindowLongPtrW(cacheEdit,GWL_STYLE)&ES_READONLY);
  checkControlColor(settings,cacheEdit,WM_CTLCOLORSTATIC);
  HWND settingsTabs=GetDlgItem(settings,3000),support=GetDlgItem(settings,3100+amsettings::count-1);
  assert(TabCtrl_GetItemCount(settingsTabs)==4);
  checkTabSurface(settingsTabs);
  wchar_t aboutTitle[16]{};TCITEMW aboutTab{};aboutTab.mask=TCIF_TEXT;aboutTab.pszText=aboutTitle;aboutTab.cchTextMax=16;
  assert(TabCtrl_GetItem(settingsTabs,3,&aboutTab) && std::wstring(aboutTitle)==L"About");
  assert(support && amwin::text(support)==L"Support on Ko-fi" && !IsWindowVisible(support));
  HWND resetDefaults=findChild(settings,L"Button",3304,L"Reset to defaults");
  HWND render=findChild(settings,L"Button",3300,L"Render selected drops");
  assert(resetDefaults && render && !IsWindowVisible(resetDefaults));
  NMHDR settingsTabChanged{settingsTabs,3000,TCN_SELCHANGE};
  auto selectSettingsTab=[&](int page){
    TabCtrl_SetCurSel(settingsTabs,page);SendMessageW(settings,WM_NOTIFY,3000,reinterpret_cast<LPARAM>(&settingsTabChanged));
  };
  selectSettingsTab(1);
  assert(IsWindowVisible(render) && !IsWindowVisible(resetDefaults));
  selectSettingsTab(3);
  assert(IsWindowVisible(support) && IsWindowEnabled(support) && std::string(AMBarPoll()).empty());
  assert(IsWindowVisible(resetDefaults) && IsWindowEnabled(resetDefaults) && !IsWindowVisible(render));
  const auto resetRect=amwin::rect(resetDefaults,settings);
  HWND fadeSlider=GetDlgItem(settings,3100+normalization_fade_index);
  HWND fadeEdit=findChild(settings,L"Edit",3200+normalization_fade_index);
  assert(fadeSlider && fadeEdit && !IsWindowVisible(fadeSlider) && !IsWindowVisible(fadeEdit));
  assert(SendMessageW(fadeSlider,TBM_GETPOS,0,0)==5000 && amwin::text(fadeEdit)==L"500.0");
  assert(SendMessageW(fadeSlider,TBM_GETRANGEMIN,0,0)==0 && SendMessageW(fadeSlider,TBM_GETRANGEMAX,0,0)==20000);
  const auto fadeHelpText=amwin::wide(amsettings::controls[normalization_fade_index].help);
  const auto diagnosticsText=amwin::wide(state["settings"]["diagnostics"]);
  HWND fadeHelp=findChild(settings,L"Static",0,fadeHelpText.c_str());
  HWND diagnostics=findChild(settings,L"Static",0,diagnosticsText.c_str());
  assert(fadeHelp && diagnostics && !IsWindowVisible(fadeHelp) && IsWindowVisible(diagnostics));
  const auto versionText=amwin::wide(state["settings"]["version"]);
  HWND version=findChild(settings,L"Static",0,versionText.c_str());
  assert(version && IsWindowVisible(version) && amwin::rect(version,settings).top==amwin::scale(settings,172));
  assert(amwin::rect(diagnostics,settings).top==amwin::scale(settings,206) && resetRect.top==amwin::scale(settings,240));
  SendMessageW(resetDefaults,BM_CLICK,0,0);auto resetEvent=std::string(AMBarPoll());
  assert(resetEvent.rfind("settings@",0)==0 && Json::parse(resetEvent.substr(9))["op"]=="reset_defaults");
  selectSettingsTab(0);
  assert(!IsWindowVisible(support) && IsWindowVisible(fadeEdit) && IsWindowVisible(fadeSlider) && IsWindowVisible(fadeHelp));
  HWND keepFX=findChild(settings,L"Button",3107,L"Keep inactive FX processing");
  assert(IsWindowVisible(keepFX) && amwin::rect(fadeHelp,settings).bottom<=amwin::rect(keepFX,settings).top);
  SetWindowTextW(fadeEdit,L"1250");SendMessageW(fadeEdit,WM_KEYDOWN,VK_RETURN,0);
  auto fadeEvent=Json::parse(std::string(AMBarPoll()).substr(9));
  assert(fadeEvent["op"]=="set" && fadeEvent["key"]=="normalize_fade_ms" && fadeEvent["value"]==1250);
  HWND monitorEdit=findChild(settings,L"Edit",3202);
  assert(monitorEdit && "Missing monitor gain edit");
  assert(amwin::text(monitorEdit)==L"-6.0");
  checkControlColor(settings,monitorEdit,WM_CTLCOLOREDIT);
  key.hwnd=monitorEdit;key.wParam='1';assert(accel->translate(&key,accel)==-1 && info(monitorEdit,0)==1 && info(monitorEdit,1)==0);
  SendMessageW(loopButton,BM_CLICK,0,0);auto settingsEvent=std::string(AMBarPoll());
  assert(Json::parse(settingsEvent.substr(9))["key"]=="loop");
  SetFocus(monitorEdit);SetWindowTextW(monitorEdit,L"-18.5");state["settings"]["values"]["monitor_gain_db"]=-12;
  assert(AMBarSetState(state.dump().c_str()) && amwin::text(monitorEdit)==L"-18.5");
  SendMessageW(monitorEdit,WM_KEYDOWN,VK_RETURN,0);assert(Json::parse(std::string(AMBarPoll()).substr(9))["value"]==-18.5);
  SetWindowTextW(monitorEdit,L"-18bad");SendMessageW(monitorEdit,WM_KEYDOWN,VK_RETURN,0);
  assert(std::string(AMBarPoll()).empty() && amwin::text(monitorEdit)==L"-12.0");
  SetWindowTextW(monitorEdit,L"   ");SendMessageW(monitorEdit,WM_KEYDOWN,VK_RETURN,0);
  assert(std::string(AMBarPoll()).empty() && amwin::text(monitorEdit)==L"-12.0");
  state["paused"]=true;assert(AMBarSetState(state.dump().c_str()));assert(IsWindowVisible(settings) && !IsWindowEnabled(GetDlgItem(settings,3101)));
  assert(IsWindowEnabled(support) && !IsWindowEnabled(resetDefaults));
  assert(!IsWindowEnabled(monitorEdit));
  checkControlColor(settings,monitorEdit,WM_CTLCOLORSTATIC);
  SendMessageW(settings,WM_CLOSE,0,0);assert(!IsWindow(settings) && std::string(AMBarPoll())=="settings:close");
  assert(AMBarSetState(state.dump().c_str()) && !FindWindowW(L"SoundPrepAppSettings",nullptr));
  state["settings"]["open"]=false;state["paused"]=false;assert(AMBarSetState(state.dump().c_str()));
  state["settings"]["open"]=true;state["settings"]["focus"]=2;assert(AMBarSetState(state.dump().c_str()));
  settings=FindWindowW(L"SoundPrepAppSettings",nullptr);assert(settings);
  std::ifstream editorFile("tests/native-editor-state.json");state["editor"]=Json::parse(editorFile);
  state["editor"]["presets"][1].erase("active"); // A legacy preset starts active.
  state["editor"]["presets"][2]["label"]="Heavy"; // Duplicate names retain distinct IDs.
  assert(AMBarSetState(state.dump().c_str()));HWND editor=FindWindowW(L"SoundPrepPresetEditor",nullptr);assert(editor && GetWindow(editor,GW_OWNER)==root);
  checkEraseBackground(editor,lightFace);
  HWND editorTabs=GetDlgItem(editor,4008);
  checkTabSurface(editorTabs);assert(TabCtrl_GetItemCount(editorTabs)==3);
  checkTabItem(editor,editorTabs,0,true,false);
  checkTabItem(editor,editorTabs,1,false,false);
  HWND reverse=findChild(editor,L"Button",4101,L"Reverse"),preserve=findChild(editor,L"Button",4102,L"Preserve Pitch");
  assert(reverse && preserve && IsWindowVisible(reverse) && IsWindowVisible(preserve));
  const auto revRect=amwin::rect(reverse,editor),preserveRect=amwin::rect(preserve,editor);
  assert(revRect.top==preserveRect.top && revRect.right<preserveRect.left && IsWindowVisible(GetDlgItem(editor,4206)));
  checkControlColor(editor,findChild(editor,L"Static",0,L"Rate"),WM_CTLCOLORSTATIC);
  checkControlColor(editor,GetDlgItem(editor,4101),WM_CTLCOLORBTN);
  HWND measurementEdit=findChild(editor,L"Edit",0,L"Loudness: off");
  assert(measurementEdit && (GetWindowLongPtrW(measurementEdit,GWL_STYLE)&ES_READONLY));
  checkControlColor(editor,measurementEdit,WM_CTLCOLORSTATIC);
  HWND analyseButton=findChild(editor,L"Button",4308,L"Analyse / refresh");
  assert(analyseButton);
  for(int page : {1,3,4,0}){
    state["editor"]["page"]=page;state["editor"]["focus"]=state["editor"]["focus"].get<int>()+1;
    assert(AMBarSetState(state.dump().c_str()) && TabCtrl_GetCurSel(editorTabs)==(page>=3?2:page));
    assert((IsWindowVisible(analyseButton)!=FALSE)==(page==1) && (IsWindowVisible(measurementEdit)!=FALSE)==(page==1));
    if(page==1){SendMessageW(analyseButton,BM_CLICK,0,0);assert(Json::parse(std::string(AMBarPoll()).substr(7))["op"]=="analyse");}
  }
  assert(!GetDlgItem(editor,4000) && IsWindowVisible(GetDlgItem(editor,4400)) && !IsWindowVisible(GetDlgItem(editor,4404)));
  checkPushToggle(editor,4401,BST_CHECKED);
  checkPushToggle(editor,4402,BST_UNCHECKED);
  HWND barButtons=findChild(editor,L"Button",4010,L"Show on bar…");
  assert(barButtons && IsWindowVisible(barButtons) && IsWindowEnabled(barButtons));
  assert((GetWindowLongPtrW(barButtons,GWL_STYLE)&BS_TYPEMASK)==BS_PUSHBUTTON);
  SendMessageW(barButtons,BM_CLICK,0,0);std::string openManager=AMBarPoll();
  assert(openManager.rfind("editor@",0)==0);
  assert((Json::parse(openManager.substr(7))==Json{{"op","manager"},{"id","heavy"}}));
  std::ifstream managerFile("tests/native-manager-state.json");state["manager"]=Json::parse(managerFile);
  invalidState=state;invalidState["manager"]["items"][1].erase("active");
  assert(!AMBarSetState(invalidState.dump().c_str()));
  invalidState=state;invalidState["manager"]["notice"]=true;
  assert(!AMBarSetState(invalidState.dump().c_str()));
  invalidState=state;
  while(invalidState["manager"]["items"].size()<=10)invalidState["manager"]["items"].push_back(state["manager"]["items"][0]);
  assert(!AMBarSetState(invalidState.dump().c_str()));
  assert(AMBarSetState(state.dump().c_str()));
  HWND manager=FindWindowW(L"SoundPrepPresetManager",nullptr);
  assert(manager && GetWindow(manager,GW_OWNER)==root && IsWindowVisible(manager) && IsWindowVisible(editor));
  SendMessageW(manager,WM_ACTIVATE,WA_INACTIVE,0);assert(IsWindow(manager) && IsWindowVisible(manager));
  assert(findChild(manager,L"Static",0,L"Active: 7 / 16") && findChild(manager,L"Static",0,L"11–12 / 12"));
  HWND inactive=findChild(manager,L"Button",5101,L"Dark 🎤");
  assert(findChild(manager,L"Button",5100,L"Heavy") && inactive && IsWindowEnabled(inactive));
  assert(GetPropW(inactive,L"AMInactive") && !IsWindowVisible(GetDlgItem(manager,5102)));
  checkPushToggle(manager,5100,BST_CHECKED);
  checkPushToggle(manager,5101,BST_UNCHECKED,GetSysColor(COLOR_GRAYTEXT));
  key.hwnd=inactive;assert(accel->translate(&key,accel)==-1 && info(inactive,0)==-1);
  auto managerEvent=[](){
    std::string event=AMBarPoll();assert(event.rfind("manager@",0)==0);
    return Json::parse(event.substr(8));
  };
  SendMessageW(inactive,BM_CLICK,0,0);
  checkPushToggle(manager,5101,BST_CHECKED);
  HWND managerNotice=findChild(manager,L"Static",0,L"Loading Dark 🎤…");
  assert(managerNotice && !GetPropW(inactive,L"AMInactive"));
  assert((managerEvent()==Json{{"op","toggle"},{"id","dark"}}));
  assert(AMBarSetState(state.dump().c_str())); // Lua kept the row inactive.
  checkPushToggle(manager,5101,BST_UNCHECKED,GetSysColor(COLOR_GRAYTEXT));
  assert(GetPropW(inactive,L"AMInactive") && amwin::text(managerNotice).empty());
  state["manager"]["items"][1]["active"]=true;state["manager"]["active_count"]=8;
  state["manager"]["items"][0]["label"]="Heavy & Wide";
  assert(AMBarSetState(state.dump().c_str()) && !GetPropW(inactive,L"AMInactive"));
  checkPushToggle(manager,5101,BST_CHECKED);
  // Deselecting the current bar preset must leave the manager in front.
  SendMessageW(GetDlgItem(manager,5100),BM_CLICK,0,0);
  checkPushToggle(manager,5100,BST_UNCHECKED,GetSysColor(COLOR_GRAYTEXT));
  assert(GetPropW(GetDlgItem(manager,5100),L"AMInactive") && amwin::text(GetDlgItem(manager,5100))==L"Heavy && Wide");
  assert(amwin::text(managerNotice)==L"Unloading Heavy & Wide…");
  assert((managerEvent()==Json{{"op","toggle"},{"id","heavy"}}));
  state["editor"]["id"]="raw";state["manager"]["items"][0]["active"]=false;state["manager"]["active_count"]=7;
  assert(AMBarSetState(state.dump().c_str()) && IsWindowVisible(manager) && IsWindowVisible(editor));
  assert(!IsWindowEnabled(GetDlgItem(manager,5201)));
  SendMessageW(GetDlgItem(manager,5200),BM_CLICK,0,0);
  assert((managerEvent()==Json{{"op","page"},{"value","prev"}}));
  auto& managerPage=state["manager"];
  managerPage["previous"]=false;managerPage["next"]=true;managerPage["page"]="1–10 / 12";
  managerPage["items"]=Json::array();
  for(int i=1;i<=10;++i)managerPage["items"].push_back({{"id","p"+std::to_string(i)},{"label","Preset "+std::to_string(i)},{"active",i<=6}});
  assert(AMBarSetState(state.dump().c_str()) && !IsWindowEnabled(GetDlgItem(manager,5200)));
  assert(IsWindowVisible(findChild(manager,L"Button",5109,L"Preset 10")));
  managerPage["total_count"]=20;managerPage["active_count"]=16;managerPage["page"]="1–10 / 20";
  managerPage["notice"]="Up to 16 presets can be active.";
  assert(AMBarSetState(state.dump().c_str()));
  assert(findChild(manager,L"Static",0,L"Active: 16 / 16") && findChild(manager,L"Static",0,L"Up to 16 presets can be active."));
  SendMessageW(GetDlgItem(manager,5109),BM_CLICK,0,0);
  checkPushToggle(manager,5109,BST_UNCHECKED,GetSysColor(COLOR_GRAYTEXT));
  assert(GetPropW(GetDlgItem(manager,5109),L"AMInactive") && amwin::text(managerNotice)==L"Up to 16 presets can be active.");
  assert((managerEvent()==Json{{"op","toggle"},{"id","p10"}}));
  SendMessageW(GetDlgItem(manager,5201),BM_CLICK,0,0);
  assert((managerEvent()==Json{{"op","page"},{"value","next"}}));
  SendMessageW(GetDlgItem(manager,5202),BM_CLICK,0,0);
  assert((managerEvent()==Json{{"op","close"}}));
  assert(!IsWindow(manager) && IsWindowVisible(editor));
  state.erase("manager");state["editor"]["id"]="heavy";
  state["editor"]["presets"][2]["active"]=false;assert(AMBarSetState(state.dump().c_str()));
  assert(!GetPropW(GetDlgItem(editor,4400),L"AMInactive") && !GetPropW(GetDlgItem(editor,4401),L"AMInactive"));
  assert(GetPropW(GetDlgItem(editor,4402),L"AMInactive") && IsWindowEnabled(GetDlgItem(editor,4402)));
  checkPushToggle(editor,4402,BST_UNCHECKED,GetSysColor(COLOR_GRAYTEXT));
  assert(amwin::rect(GetDlgItem(editor,4400),editor).top==amwin::rect(GetDlgItem(editor,4403),editor).top);
  SendMessageW(GetDlgItem(editor,4402),BM_CLICK,0,0);assert(Json::parse(std::string(AMBarPoll()).substr(7))["value"]=="dark");
  checkPushToggle(editor,4402,BST_CHECKED,GetSysColor(COLOR_GRAYTEXT));
  checkPushToggle(editor,4401,BST_UNCHECKED);
  HWND editorNotice=findChild(editor,L"Static",0,L"Loading Heavy…");assert(editorNotice);
  state["editor"]["id"]="dark";assert(AMBarSetState(state.dump().c_str()));
  checkPushToggle(editor,4402,BST_CHECKED,GetSysColor(COLOR_GRAYTEXT));
  state["paused"]=true;assert(AMBarSetState(state.dump().c_str()) && !IsWindowEnabled(barButtons));
  state["paused"]=false;state["editor"]["id"]="heavy";state["editor"]["presets"][2]["active"]=true;
  assert(AMBarSetState(state.dump().c_str()) && !GetPropW(GetDlgItem(editor,4402),L"AMInactive"));
  SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);assert(IsWindowVisible(editor));
  HWND rateEdit=GetDlgItem(editor,4204);assert(amwin::text(rateEdit)==L"0.72");
  checkControlColor(editor,rateEdit,WM_CTLCOLOREDIT);
  key.hwnd=rateEdit;assert(accel->translate(&key,accel)==-1 && info(rateEdit,0)==1);
  SetFocus(rateEdit);SetWindowTextW(rateEdit,L"0.63");state["editor"]["values"]["rate"]=1.2;
  assert(AMBarSetState(state.dump().c_str()) && amwin::text(rateEdit)==L"0.63");
  SendMessageW(rateEdit,WM_KEYDOWN,VK_RETURN,0);auto editEvent=Json::parse(std::string(AMBarPoll()).substr(7));
  assert(editEvent["id"]=="heavy" && editEvent["key"]=="rate" && editEvent["value"]==.63);
  SetWindowTextW(rateEdit,L"bad");SendMessageW(rateEdit,WM_KEYDOWN,VK_RETURN,0);assert(std::string(AMBarPoll()).empty());
  SetWindowTextW(rateEdit,L"0.81");SendMessageW(GetDlgItem(editor,4400),BM_CLICK,0,0);
  editEvent=Json::parse(std::string(AMBarPoll()).substr(7));assert(editEvent["id"]=="heavy" && editEvent["key"]=="rate" && editEvent["value"]==.81);
  assert(Json::parse(std::string(AMBarPoll()).substr(7))["value"]=="raw");
  checkPushToggle(editor,4400,BST_CHECKED);checkPushToggle(editor,4401,BST_UNCHECKED);
  assert(amwin::text(editorNotice).empty());
  state["editor"]["id"]="raw";state["editor"]["values"]["metric"]="zwicker_p95";
  assert(AMBarSetState(state.dump().c_str()));assert(!IsWindowEnabled(GetDlgItem(editor,4100)) && !IsWindowEnabled(GetDlgItem(editor,4003)));
  assert(IsWindowEnabled(barButtons));
  assert(SendMessageW(GetDlgItem(editor,4400),BM_GETCHECK,0,0)==BST_CHECKED && SendMessageW(GetDlgItem(editor,4401),BM_GETCHECK,0,0)==BST_UNCHECKED);
  assert(!IsWindowEnabled(GetDlgItem(editor,4206)) && !IsWindowEnabled(GetDlgItem(editor,4209)) && IsWindowEnabled(GetDlgItem(editor,4210)));
  state["paused"]=true;assert(AMBarSetState(state.dump().c_str()));assert(IsWindowVisible(editor) && !IsWindowEnabled(GetDlgItem(editor,4107)));
  for(int i=0;i<4;++i)assert(!IsWindowEnabled(GetDlgItem(editor,4400+i)));
  SendMessageW(editor,WM_CLOSE,0,0);assert(!IsWindow(editor) && std::string(AMBarPoll())=="editor:close");
  assert(AMBarSetState(state.dump().c_str()) && !Json::parse(AMBarGeometry())["editor_open"].get<bool>()); // Geometry, not FindWindow: a live REAPER on the same desktop may own an editor window of the same class.
  state["paused"]=false;state["editor"]["focus"]=2;assert(AMBarSetState(state.dump().c_str()));editor=FindWindowW(L"SoundPrepPresetEditor",nullptr);assert(editor);
  assert(amwin::text(GetDlgItem(editor,4401))==L"Heavy"); // Recreated windows refill unchanged choices.
  auto originalPresets=state["editor"]["presets"];
  auto& editorPresets=state["editor"]["presets"];
  while(editorPresets.size()<21){
    auto i=editorPresets.size();
    editorPresets.push_back({{"id","preset"+std::to_string(i)},{"label","長いプリセット名 — Microphone 🎤 ambience"},{"active",i%2==0}});
  }
  assert(AMBarSetState(state.dump().c_str()));
  assert(amwin::rect(GetDlgItem(editor,4409),editor).top>amwin::rect(GetDlgItem(editor,4400),editor).top);
  for(int i=0;i<21;++i){HWND b=GetDlgItem(editor,4400+i);RECT r=amwin::rect(b,editor);assert(IsWindowVisible(b) && r.left>=0 && r.right<=amwin::scale(editor,680) && r.bottom<amwin::rect(GetDlgItem(editor,4001),editor).top);}
  SendMessageW(GetDlgItem(editor,4409),BM_CLICK,0,0);assert(Json::parse(std::string(AMBarPoll()).substr(7))["value"]=="preset9");
  RECT editorRect{};GetWindowRect(editor,&editorRect);SetWindowPos(editor,nullptr,0,0,editorRect.right-editorRect.left,amwin::scale(editor,500),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
  SendMessageW(editor,WM_VSCROLL,SB_BOTTOM,0);RECT editorClient{};GetClientRect(editor,&editorClient);RECT doneRect=amwin::rect(GetDlgItem(editor,4009),editor);
  assert(doneRect.top>=0 && doneRect.bottom<=editorClient.bottom);
  SetWindowPos(editor,nullptr,0,0,editorRect.right-editorRect.left,editorRect.bottom-editorRect.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);SendMessageW(editor,WM_VSCROLL,SB_TOP,0);
  while(editorPresets.size()<amcontract::max_presets){
    auto id="p"+std::to_string(editorPresets.size());
    editorPresets.push_back({{"id",id},{"label",id},{"active",false}});
  }
  state["editor"]["id"]="heavy";assert(AMBarSetState(state.dump().c_str()));
  assert(IsWindowEnabled(GetDlgItem(editor,4300)) && IsWindowEnabled(GetDlgItem(editor,4301)));
  editorPresets.push_back({{"id","last"},{"label","Last"},{"active",false}});assert(AMBarSetState(state.dump().c_str()));
  assert(IsWindowVisible(GetDlgItem(editor,4464)) && !IsWindowEnabled(GetDlgItem(editor,4300)) && !IsWindowEnabled(GetDlgItem(editor,4301)));
  editorPresets.push_back({{"id","extra"},{"label","Extra"},{"active",false}});assert(!AMBarSetState(state.dump().c_str()));
  state["editor"]["id"]="raw";
  state["editor"]["presets"]=Json::array({originalPresets[0],originalPresets[3],originalPresets[1]});assert(AMBarSetState(state.dump().c_str()));
  assert(!IsWindowVisible(GetDlgItem(editor,4403)) && SendMessageW(GetDlgItem(editor,4400),BM_GETCHECK,0,0)==BST_CHECKED);
  SendMessageW(GetDlgItem(editor,4401),BM_CLICK,0,0);assert(Json::parse(std::string(AMBarPoll()).substr(7))["value"]=="reverse");
  auto openSettings=state["settings"],openEditor=state["editor"];
  state.erase("channels");state.erase("settings");state.erase("editor");
  assert(AMBarSetState(state.dump().c_str()) && !IsWindow(settings) && !IsWindow(editor));
  assert(!FindWindowW(L"SoundPrepMicrophones",nullptr) && std::string(AMBarPoll()).empty());
  state["settings"]=openSettings;state["editor"]=openEditor;assert(AMBarSetState(state.dump().c_str()));
  settings=FindWindowW(L"SoundPrepAppSettings",nullptr);editor=FindWindowW(L"SoundPrepPresetEditor",nullptr);
  assert(settings && editor && amwin::text(GetDlgItem(editor,4401))==L"Reverse");
  HWND downmix=GetDlgItem(bar,100+amcontract::downmix);assert(downmix && !IsWindowVisible(downmix));
  HWND ambisonics=GetDlgItem(bar,100+amcontract::ambisonics);assert(ambisonics && !IsWindowVisible(ambisonics));
  assert(SendMessageW(downmix,BM_GETCHECK,0,0)==BST_UNCHECKED);
  assert(Json::parse(AMBarGeometry())["downmix_visible"]==false && Json::parse(AMBarGeometry())["downmix"]==false);
  // At 700 logical pixels the Downmix control wraps to a second row.
  // At 800 pixels the narrowed popups leave room for Ambisonics on the same row.
  SetWindowPos(list,nullptr,original.left,original.top,amwin::scale(root,700),amwin::scale(root,400),SWP_NOZORDER|SWP_NOACTIVATE);
  assert(Json::parse(AMBarGeometry())["height"]==amwin::scale(root,72));
  state["multichannel"]=true;assert(AMBarSetState(state.dump().c_str()));
  assert(IsWindowVisible(downmix) && amwin::text(downmix)==L"Downmix");
  assert(Json::parse(AMBarGeometry())["height"]==amwin::scale(root,98));
  SendMessageW(downmix,BM_CLICK,0,0);assert(std::string(AMBarPoll())=="downmix");
  state["downmix"]=true;assert(AMBarSetState(state.dump().c_str()));
  assert(SendMessageW(downmix,BM_GETCHECK,0,0)==BST_CHECKED);
  assert(Json::parse(AMBarGeometry())["downmix_visible"]==true && Json::parse(AMBarGeometry())["downmix"]==true);
  SendMessageW(downmix,BM_CLICK,0,0);assert(std::string(AMBarPoll())=="downmix");
  state["downmix"]=false;assert(AMBarSetState(state.dump().c_str()));
  assert(SendMessageW(downmix,BM_GETCHECK,0,0)==BST_UNCHECKED);
  SetWindowPos(list,nullptr,original.left,original.top,amwin::scale(root,800),amwin::scale(root,400),SWP_NOZORDER|SWP_NOACTIVATE);
  assert(!IsWindowVisible(ambisonics) && Json::parse(AMBarGeometry())["height"]==amwin::scale(root,72));
  state["ambisonics_available"]=true;assert(AMBarSetState(state.dump().c_str()));
  assert(IsWindowVisible(ambisonics) && amwin::text(ambisonics)==L"AmbiX" && SendMessageW(ambisonics,BM_GETCHECK,0,0)==BST_UNCHECKED);
  assert(Json::parse(AMBarGeometry())["height"]==amwin::scale(root,72));
  state["ambisonics"]=true;assert(AMBarSetState(state.dump().c_str()));
  assert(SendMessageW(ambisonics,BM_GETCHECK,0,0)==BST_CHECKED);
  SendMessageW(ambisonics,BM_CLICK,0,0);assert(std::string(AMBarPoll())=="ambisonics");
  state["ambisonics"]=false;assert(AMBarSetState(state.dump().c_str()));
  assert(SendMessageW(ambisonics,BM_GETCHECK,0,0)==BST_UNCHECKED);
  SetWindowPos(list,nullptr,original.left,original.top,amwin::scale(root,300),amwin::scale(root,129),SWP_NOZORDER|SWP_NOACTIVATE);
  assert(amwin::text(downmix)==L"DM" && Json::parse(AMBarGeometry())["height"]==amwin::scale(root,80));
  assert(amwin::text(ambisonics)==L"Amb");
  state["ambisonics_available"]=false;assert(AMBarSetState(state.dump().c_str()));
  assert(!IsWindowVisible(ambisonics) && IsWindowVisible(downmix));
  state["multichannel"]=false;assert(AMBarSetState(state.dump().c_str()));
  assert(!IsWindowVisible(downmix) && Json::parse(AMBarGeometry())["height"]==amwin::scale(root,80));
  state["multichannel"]=true;assert(AMBarSetState(state.dump().c_str()));
  SetWindowPos(list,nullptr,original.left,original.top,original.right-original.left,original.bottom-original.top,SWP_NOZORDER|SWP_NOACTIVATE);
  state["macros"]=Json::array();
  for(int i=1;i<=16;++i)state["macros"].push_back({{"id","preset"+std::to_string(i)},{"label","Long preset name 日本語 "+std::to_string(i)}});
  state["macros"][0]["label"]="音声🎧  素材";
  state["active"]="preset4";assert(AMBarSetState(state.dump().c_str()));
  auto tooMany=state;tooMany["macros"].push_back({{"id","extra"},{"label","Extra"}});assert(!AMBarSetState(tooMany.dump().c_str()));
  assert(SendMessageW(GetDlgItem(bar,203),BM_GETCHECK,0,0)==BST_CHECKED);
  SendMessageW(GetDlgItem(bar,208),BM_CLICK,0,0);assert(std::string(AMBarPoll())=="macro:preset9");
  checkPushToggle(bar,208,BST_CHECKED);checkPushToggle(bar,203,BST_UNCHECKED);checkPushToggle(bar,100+amcontract::raw,BST_UNCHECKED);
  HWND barStatus=findChild(bar,L"Static",0,L"Loading Long preset name 日本語 9…");assert(barStatus);
  SendMessageW(GetDlgItem(bar,215),BM_CLICK,0,0);assert(std::string(AMBarPoll())=="macro:preset16");
  checkPushToggle(bar,215,BST_CHECKED);checkPushToggle(bar,208,BST_UNCHECKED);
  SendMessageW(GetDlgItem(bar,100+amcontract::raw),BM_CLICK,0,0);assert(std::string(AMBarPoll())=="raw");
  checkPushToggle(bar,100+amcontract::raw,BST_CHECKED);checkPushToggle(bar,215,BST_UNCHECKED);
  assert(amwin::text(barStatus)==amwin::wide(state.at("status")));
  state["paused"]=true;assert(AMBarSetState(state.dump().c_str()));
  for(int i=200;i<216;++i)assert(!IsWindowEnabled(GetDlgItem(bar,i)));
  assert(!IsWindowEnabled(GetDlgItem(bar,100+amcontract::normalize)) && !IsWindowEnabled(downmix));
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(100+amcontract::downmix,BN_CLICKED),0);assert(std::string(AMBarPoll()).empty());
  SendMessageW(bar,WM_COMMAND,MAKEWPARAM(200,BN_CLICKED),0);assert(std::string(AMBarPoll()).empty());
  state["paused"]=false;assert(AMBarSetState(state.dump().c_str()));
  // Exercise both sides of every compact/two-row breakpoint using real HWNDs.
  // Visible controls must fit; narrow docks must keep Edit/Quit reachable.
  for(int channels:{2,6,4}) {
    bool multichannel=channels>2,ambisonicsAvailable=channels==4;
    state["multichannel"]=multichannel;state["ambisonics_available"]=ambisonicsAvailable;assert(AMBarSetState(state.dump().c_str()));
    for(int width:{299,300,320,359,360,415,416,736,737,847,848,879,880,1000})for(int height:{53,54,87,88,113,114,180}) {
      SetWindowPos(list,nullptr,original.left,original.top,amwin::scale(root,width),amwin::scale(root,height),SWP_NOZORDER|SWP_NOACTIVATE);
      auto g=Json::parse(AMBarGeometry());
      assert(g["list_height"].get<int>()>0 && g["height"].get<int>()>=0);
      if(g["hidden"].get<bool>())continue;
      if(width==300)assert(amwin::text(GetDlgItem(bar,200))==L"音声🎧" && amwin::text(GetDlgItem(bar,100+amcontract::raw))==L"Raw");
      RECT client{};GetClientRect(bar,&client);
      for(int id=100;id<100+amcontract::control_count;++id) {
        HWND control=GetDlgItem(bar,id);if(!IsWindowVisible(control))continue;
        RECT r=amwin::rect(control,bar);
        assert(r.left>=0 && r.top>=0 && r.right<=client.right && r.bottom<=client.bottom);
      }
      assert(IsWindowVisible(GetDlgItem(bar,100+amcontract::edit)) && IsWindowVisible(GetDlgItem(bar,100+amcontract::quit)));
      assert(static_cast<bool>(IsWindowVisible(downmix))==(multichannel && height>=amcontract::minimal_height));
      assert(static_cast<bool>(IsWindowVisible(ambisonics))==(ambisonicsAvailable && height>=amcontract::minimal_height));
      int right=0;
      for(int id=200;id<216;++id){HWND button=GetDlgItem(bar,id);assert(IsWindowVisible(button));auto r=amwin::rect(button,bar);
        assert(r.left>=right && r.right<=client.right && r.top>=0 && r.bottom<=client.bottom);right=r.right;
      }
    }
  }
  state.erase("downmix");state.erase("multichannel");state.erase("ambisonics");state.erase("ambisonics_available");assert(AMBarSetState(state.dump().c_str()));
  assert(!IsWindowVisible(downmix) && SendMessageW(downmix,BM_GETCHECK,0,0)==BST_UNCHECKED);
  assert(!IsWindowVisible(ambisonics) && SendMessageW(ambisonics,BM_GETCHECK,0,0)==BST_UNCHECKED);
  SetWindowPos(list,nullptr,original.left,original.top,original.right-original.left,original.bottom-original.top,SWP_NOZORDER|SWP_NOACTIVATE);
  AMBarDetach();assert(!IsWindow(settings) && !IsWindow(editor));RECT restored=amwin::rect(list,root);assert(EqualRect(&original,&restored));assert(std::string(AMBarGeometry())=="{}");
  // Reattach in dark mode using the classes first registered in light mode.
  static bool hostDark=true;
  appsDark=true;
  AMBarRegisterTheme(+[](const char* name)->void*{
    assert(!std::strcmp(name,"IsDarkMode"));return reinterpret_cast<void*>(+[](){return hostDark;});
  });
  assert(AMBarAttach(root,list) && AMBarSetState(state.dump().c_str()));
  bar=FindWindowExW(root,nullptr,L"AuditionMacroBar",nullptr);
  assert(bar && GetClassLongPtrW(bar,GCLP_HBRBACKGROUND)==0);
  settings=FindWindowW(L"SoundPrepAppSettings",nullptr);editor=FindWindowW(L"SoundPrepPresetEditor",nullptr);
  const COLORREF darkFace=RGB(0x2B,0x2B,0x2B);
  const COLORREF lightText=RGB(0xF2,0xF2,0xF2);
  checkEraseBackground(bar,darkFace);
  checkEraseBackground(settings,darkFace);
  checkEraseBackground(editor,darkFace);
  checkDarkControlColor(bar,GetDlgItem(bar,100+amcontract::raw),WM_CTLCOLORBTN,lightText);
  checkPushToggle(bar,100+amcontract::raw,BST_UNCHECKED,lightText);
  checkPushToggle(bar,203,BST_CHECKED,lightText);
  checkPushToggleFace(bar,100+amcontract::raw,true);
  checkPushToggleFace(bar,203,true);
  checkComboFace(bar,100+amcontract::target,true);
  editorTabs=GetDlgItem(editor,4008);
  TabCtrl_SetCurSel(editorTabs,0);
  checkTabItem(editor,editorTabs,0,true,true);
  checkTabItem(editor,editorTabs,1,false,true);
  checkPushToggle(editor,4400,BST_CHECKED,lightText);
  state["editor"]["presets"][1]["active"]=false;assert(AMBarSetState(state.dump().c_str()));
  checkPushToggle(editor,4401,BST_UNCHECKED,RGB(0x9E,0x9E,0x9E));
  checkDarkControlColor(editor,findChild(editor,L"Static",0,L"Rate"),WM_CTLCOLORSTATIC,lightText);
  monitorEdit=GetDlgItem(settings,3202);
  checkDarkControlColor(settings,monitorEdit,WM_CTLCOLOREDIT,lightText);
  // Flip each source while the other stays dark, keeping the button and bar state intact.
  HWND preset=GetDlgItem(bar,203);
  bool themeChanged=false;
  assert(SetWindowSubclass(preset,observeThemeChange,1,reinterpret_cast<DWORD_PTR>(&themeChanged)));
  target=GetDlgItem(bar,100+amcontract::target);
  monitor=GetDlgItem(bar,100+amcontract::monitor);
  assert(target && monitor);
  for(bool* setting:{&hostDark,&appsDark}){
    for(bool dark:{false,true}){
      *setting=dark;
      themeChanged=false;
      ValidateRect(target,nullptr);
      ValidateRect(monitor,nullptr);
      assert(AMBarSetState(state.dump().c_str()));
      RECT r{};
      assert(GetUpdateRect(target,&r,FALSE));
      assert(GetUpdateRect(monitor,&r,FALSE));
      assert(themeChanged && GetDlgItem(bar,203)==preset);
      checkEraseBackground(bar,dark?darkFace:lightFace);
      if(dark)checkDarkControlColor(bar,preset,WM_CTLCOLORBTN,lightText);
      else checkControlColor(bar,preset,WM_CTLCOLORBTN);
      checkPushToggle(bar,203,BST_CHECKED,dark?lightText:GetSysColor(COLOR_BTNTEXT));
    }
  }
  assert(RemoveWindowSubclass(preset,observeThemeChange,1));
  state["active"]="raw";state["channels"]=openChannels;assert(AMBarSetState(state.dump().c_str()));
  checkPushToggle(bar,100+amcontract::raw,BST_CHECKED,lightText);
  checkPushToggle(bar,203,BST_UNCHECKED,lightText);
  microphones=FindWindowW(L"SoundPrepMicrophones",nullptr);
  checkEraseBackground(microphones,darkFace);
  checkDarkControlColor(microphones,GetDlgItem(microphones,2100),WM_CTLCOLORBTN,lightText);
  checkPushToggle(microphones,2100,BST_CHECKED,lightText);
  checkPushToggle(microphones,2202,BST_UNCHECKED,lightText);
  assert(GetWindowLongPtrW(GetDlgItem(microphones,2100),GWL_STYLE)&BS_MULTILINE);
  state["paused"]=true;assert(AMBarSetState(state.dump().c_str()) && !IsWindowEnabled(monitorEdit));
  checkDarkControlColor(settings,monitorEdit,WM_CTLCOLORSTATIC,RGB(0x9E,0x9E,0x9E));
  AMBarDetach();
  HWND arrange=create(L"AMTestArrange",500,550,600,180,root,1000),tcp=create(L"REAPERTCPDisplay",10,550,450,180,root),wave=create(L"AMTestWave",10,750,1000,80,root,1046);assert(tcp);
  HWND canvas=create(L"AMTestCanvas",0,0,500,150,arrange);assert(canvas);
  SetWindowSubclass(list,listNative,1,reinterpret_cast<DWORD_PTR>(arrange));
  assert(AMDropAttachSources(root,arrange,wave,list,&root,9000,get));
  gesture={};SendMessageW(arrange,WM_DROPFILES,reinterpret_cast<WPARAM>(payload()),0);assert(nativeDrops==1 && processed==0);items.clear();
  for(int source:{1,2})for(HWND target:{arrange,tcp}){
    gesture={};gesture.origin=source;gesture.source=source==1?wave:list;gesture.depth=1;gesture.dragging=true;gesture.paths={"c:/素材/slam.wav"};
    SendMessageW(target,WM_DROPFILES,reinterpret_cast<WPARAM>(payload()),0);assert(items.size()==1 && undoLabel=="Insert SoundPrep");items.clear();
  }
  assert(processed==4 && nativeDrops==5);
  // Child canvas and screen-coordinate delivery were absent from the old fixture.
  for(HWND target:{canvas,root}){
    gesture={};gesture.origin=1;gesture.source=wave;gesture.depth=1;gesture.dragging=true;gesture.paths={"C:\\素材\\slam.wav"};
    auto h=payload();if(target==root){auto* d=static_cast<DROPFILES*>(GlobalLock(h));d->pt={20,20};ClientToScreen(arrange,&d->pt);d->fNC=TRUE;GlobalUnlock(h);}
    SendMessageW(target,WM_DROPFILES,reinterpret_cast<WPARAM>(h),0);assert(items.size()==1 && undoLabel=="Insert SoundPrep");items.clear();
  }
  assert(processed==6);
  // Real subclass chain, no WM_DROPFILES and no manufactured Gesture state.
  // The receiver clears its live selection during insertion; the frozen range survives.
  POINT saved{},point{30,30};GetCursorPos(&saved);ClientToScreen(arrange,&point);SetCursorPos(point.x,point.y);
  modalInsert=true;dialogMovesPointer=true;selectionStart=.2;selectionEnd=.7;
  SendMessageW(wave,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
  assert(items.size()==1 && processed==7 && undoLabel=="Insert SoundPrep" && !busy);items.clear();
  reject=true;selectionStart=.2;selectionEnd=.7;SetCursorPos(point.x,point.y);
  SendMessageW(wave,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));assert(items.empty() && processed==7 && !busy);
  const auto beforeClick=captures,blocksBeforeClick=undoBlocks;
  modalInsert=false;dialogMovesPointer=false;reject=false;SendMessageW(wave,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));assert(items.empty() && processed==7 && !busy && captures==beforeClick);
  assert(undoBlocks==blocksBeforeClick && nativeDrag==nullptr);
  // A newly clicked row must replace the old selection in the captured paths.
  LVCOLUMNW column{};column.mask=LVCF_WIDTH;column.cx=600;ListView_InsertColumn(list,0,&column);
  HWND pathField=CreateWindowExW(0,L"EDIT",L"C:\\素材",WS_CHILD,0,0,100,20,root,reinterpret_cast<HMENU>(1002),amwin::module(),nullptr);assert(pathField);
  for(auto text:{L"C:\\素材\\old.wav",L"slam.wav"}){
    LVITEMW row{};row.mask=LVIF_TEXT;row.iItem=ListView_GetItemCount(list);row.pszText=const_cast<wchar_t*>(text);ListView_InsertItem(list,&row);
  }
  ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);modalList=true;selectionStart=.2;selectionEnd=.7;
  SendMessageW(list,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
  assert(items.size()==1 && processed==8 && undoLabel=="Insert SoundPrep" && !busy);
  assert(gesture.paths.size()==1 && samePath(gesture.paths[0],"C:\\素材\\slam.wav"));items.clear();modalList=false;
  // REAPER 7.81 posts WM_DROPFILES after its button-down loop returns.
  modalList=true;postListDrop=true;ListView_SetItemState(list,-1,0,LVIS_SELECTED);
  SendMessageW(list,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));assert(items.empty());
  MSG delivery{};assert(PeekMessageW(&delivery,arrange,WM_DROPFILES,WM_DROPFILES,PM_REMOVE));DispatchMessageW(&delivery);
  assert(items.size()==1 && processed==9 && undoLabel=="Insert SoundPrep");items.clear();modalList=false;
  // Absolute search rows and relative folder rows may occur in the same batch.
  ListView_SetItemState(list,0,LVIS_SELECTED,LVIS_SELECTED);SetWindowTextW(pathField,L"C:\\素材\\");
  auto selected=selectedPaths(2);assert(selected.size()==2 && samePath(selected[0],"C:\\素材\\old.wav") && samePath(selected[1],"C:\\素材\\slam.wav"));
  SetWindowTextW(pathField,L"Unresolved database");assert(selectedPaths(2).empty());
  canonicalRows={L"C:\\素材\\a\\same.wav",L"C:\\素材\\b\\same.wav"};
  SendMessageW(root,WM_COMMAND,42026,0);SendMessageW(root,WM_COMMAND,42091,0);
  auto displayBefore=displayOptions;selected=selectedPaths(2);
  assert(selected.size()==2 && samePath(selected[0],"C:\\素材\\a\\same.wav") && samePath(selected[1],"C:\\素材\\b\\same.wav"));
  assert(displayOptions==displayBefore);
  SendMessageW(root,WM_COMMAND,42134,0);displayBefore=displayOptions;
  assert(selectedPaths(2).size()==2 && displayOptions==displayBefore);
  canonicalRows[1]=L"unresolved.wav";
  assert(selectedPaths(2).empty() && displayOptions==displayBefore);
  SetCursorPos(saved.x,saved.y);
  reject=true;int before=nativeDrops;gesture={};gesture.origin=1;gesture.source=wave;gesture.depth=1;gesture.dragging=true;gesture.paths={"C:\\素材\\slam.wav"};SendMessageW(arrange,WM_DROPFILES,reinterpret_cast<WPARAM>(payload()),0);assert(items.empty() && nativeDrops==before);
  AMDropDetach();AMWinSearchDetach();AMBarKeyboardRegister(registerApi,false);
  assert(apis.count("-accelerator") && apis.count("-hwnd_info"));DestroyWindow(root);
  std::cout<<"PASS: Win32 Unicode search/IME/CAS, atomic replacement, embedded layout/restore, search draft/edit/error, drop provenance/transaction/rollback guard\n";
}
