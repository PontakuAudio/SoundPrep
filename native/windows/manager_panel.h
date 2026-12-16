// Owned popup, positioned at the Media Explorer bar like the microphone panel.
struct ManagerPanel {
  static constexpr int rowCount=amcontract::manager_page_size,firstRow=5100;
  static constexpr int prevId=5200,nextId=5201,doneId=5202;
  static constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN;
  static constexpr DWORD exStyle=WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT;
  HWND window=nullptr,anchor=nullptr,count=nullptr,notice=nullptr,page=nullptr;
  HWND previous=nullptr,next=nullptr,done=nullptr;
  HFONT font=nullptr;
  std::array<HWND,rowCount> rows{};
  Json items=Json::array();
  int slots=0,activeCount=0;
  ~ManagerPanel(){close(false);}

  HWND child(const wchar_t* cls,const wchar_t* title,DWORD flags,int id){
    HWND control=CreateWindowExW(0,cls,title,WS_CHILD|WS_VISIBLE|flags,0,0,1,1,window,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),amwin::module(),nullptr);
    SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
    SetWindowSubclass(control,keyProc,1,reinterpret_cast<DWORD_PTR>(this));
    return control;
  }
  void position(){
    if(!window || !IsWindow(anchor))return;
    const int footer=62+slots*30;
    RECT frame{0,0,amwin::scale(anchor,360),amwin::scale(anchor,footer+38)};
    AdjustWindowRectExForDpi(&frame,style,FALSE,exStyle,GetDpiForWindow(anchor));
    RECT a{};GetWindowRect(anchor,&a);
    MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(anchor,MONITOR_DEFAULTTONEAREST),&monitor);
    const auto width=frame.right-frame.left,height=frame.bottom-frame.top;
    const auto x=std::max(monitor.rcWork.left,std::min(a.left,monitor.rcWork.right-width));
    const auto y=a.bottom+height<=monitor.rcWork.bottom?a.bottom:std::max(monitor.rcWork.top,a.top-height);
    SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    auto place=[this](HWND control,int x,int y,int w,int h){
      SetWindowPos(control,nullptr,amwin::scale(anchor,x),amwin::scale(anchor,y),
        amwin::scale(anchor,w),amwin::scale(anchor,h),SWP_NOZORDER|SWP_NOACTIVATE);
    };
    place(count,12,10,336,18);place(notice,12,32,336,18);
    for(int i=0;i<rowCount;++i)place(rows[i],12,56+i*30,336,26);
    place(previous,12,footer,64,26);place(page,80,footer+5,116,18);
    place(next,200,footer,64,26);place(done,284,footer,64,26);
  }
  void create(){
    const auto cls=registerDialogClass(L"SoundPrepPresetManager",proc);
    window=CreateWindowExW(exStyle,cls,L"Preset Manager",style,0,0,1,1,
      GetAncestor(anchor,GA_ROOT),nullptr,amwin::module(),this);
    if(!window)throw std::runtime_error("Cannot create preset manager");
    count=child(L"STATIC",L"",SS_NOPREFIX,0);
    notice=child(L"STATIC",L"",SS_NOPREFIX|SS_ENDELLIPSIS,0);
    for(int i=0;i<rowCount;++i){
      rows[i]=child(L"BUTTON",L"",WS_TABSTOP|pushToggleStyle(),firstRow+i);
      preparePushToggle(rows[i]);
    }
    previous=child(L"BUTTON",L"Prev",WS_TABSTOP|BS_PUSHBUTTON,prevId);
    page=child(L"STATIC",L"",SS_CENTER|SS_NOPREFIX,0);
    next=child(L"BUTTON",L"Next",WS_TABSTOP|BS_PUSHBUTTON,nextId);
    done=child(L"BUTTON",L"Done",WS_TABSTOP|BS_PUSHBUTTON,doneId);
    if(effectiveDarkMode())applyDarkTheme(window);
  }
  void setRowActive(HWND row,bool active){
    if(active)RemovePropW(row,L"AMInactive");else SetPropW(row,L"AMInactive",reinterpret_cast<HANDLE>(1));
    SendMessageW(row,BM_SETCHECK,active?BST_CHECKED:BST_UNCHECKED,0);
  }
  void update(const Json& state,bool paused,HWND a,HFONT f){
    if(!state.value("open",false) || paused || !IsWindowVisible(a)){close(false);return;}
    anchor=a;font=f;
    const bool fresh=!window;
    if(fresh)create();
    const int capacity=std::min(rowCount,state.at("total_count").get<int>());
    if(fresh || capacity!=slots){slots=capacity;position();}
    activeCount=state.at("active_count").get<int>();
    amwin::text(count,"Active: "+std::to_string(activeCount)+" / "+std::to_string(amcontract::max_macros));
    amwin::text(notice,state.at("notice"));amwin::text(page,state.at("page"));
    EnableWindow(previous,state.at("previous").get<bool>());EnableWindow(next,state.at("next").get<bool>());
    items=state.at("items");
    for(int i=0;i<rowCount;++i){
      HWND row=rows[i];
      if(i>=static_cast<int>(items.size())){ShowWindow(row,SW_HIDE);continue;}
      const auto& item=items[i];
      auto label=amwin::wide(item.at("label"));
      for(size_t pos=0;(pos=label.find(L'&',pos))!=std::wstring::npos;pos+=2)label.insert(pos,1,L'&');
      SetWindowTextW(row,label.c_str());
      setRowActive(row,item.at("active").get<bool>());
      ShowWindow(row,SW_SHOWNOACTIVATE);
    }
    if(fresh){ShowWindow(window,SW_SHOW);SetFocus(items.empty()?done:rows[0]);}
  }
  void send(const Json& event){enqueue("manager@"+event.dump());}
  void click(int id){
    if(id>=firstRow && id<firstRow+static_cast<int>(items.size())){
      HWND row=rows[id-firstRow];const auto& item=items.at(id-firstRow);
      bool active=SendMessageW(row,BM_GETCHECK,0,0)==BST_CHECKED;
      if(active || activeCount<static_cast<int>(amcontract::max_macros)){
        setRowActive(row,!active);
        amwin::text(notice,(active?"Unloading ":"Loading ")+item.at("label").get<std::string>()+"…");
        flushPresetPaint(window);
      }
      send({{"op","toggle"},{"id",item.at("id")}});
    }else if(id==prevId || id==nextId)send({{"op","page"},{"value",id==nextId?"next":"prev"}});
    else if(id==doneId)close(true);
  }
  void close(bool notify){
    if(!window)return;
    HWND old=window;window=nullptr;
    for(HWND row:rows)RemovePropW(row,L"AMInactive");
    DestroyWindow(old);
    if(notify)send({{"op","close"}});
  }
  static LRESULT CALLBACK keyProc(HWND w,UINT m,WPARAM p,LPARAM l,UINT_PTR,DWORD_PTR data){
    auto self=reinterpret_cast<ManagerPanel*>(data);
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,keyProc,1);
    if(m==WM_KEYDOWN){
      if(p==VK_ESCAPE){self->close(true);return 0;}
      if(p==VK_TAB){SetFocus(GetNextDlgTabItem(self->window,w,(GetKeyState(VK_SHIFT)&0x8000)!=0));return 0;}
      if(p==VK_RETURN){SendMessageW(w,BM_CLICK,0,0);return 0;}
    }
    return DefSubclassProc(w,m,p,l);
  }
  static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM p,LPARAM l){
    auto self=reinterpret_cast<ManagerPanel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if(m==WM_NCCREATE){
      self=static_cast<ManagerPanel*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
      SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(m>=WM_CTLCOLORMSGBOX && m<=WM_CTLCOLORSTATIC)return dialogControlColor(w,m,p,l);
    if(m==WM_ERASEBKGND)return dialogEraseBackground(w,p);
    if(m==WM_DRAWITEM && drawPushToggle(reinterpret_cast<const DRAWITEMSTRUCT*>(l)))return TRUE;
    // Stay open when preset toggles load or unload FX in REAPER and steal activation.
    // Done, Esc, X, or a Lua state update can close the manager.
    if(self && m==WM_CLOSE){self->close(true);return 0;}
    if(self && m==WM_COMMAND && HIWORD(p)==BN_CLICKED){
      try{self->click(LOWORD(p));}catch(...){}return 0;
    }
    return DefWindowProcW(w,m,p,l);
  }
};
