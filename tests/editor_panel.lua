local Editor=require('am.editor_panel');local App=require('am.app');local Model=require('am.model');local J=require('am.json');local U=require('am.util');local Bar=require('am.bar')
local project={};local active=project;local calls={};local clock=0
local bank=setmetatable({macros={},tracks={},r={},
  valid=function(_,t)return t and not t.deleted end,
  add_macro=function(self,m)
    assert(m.id~=self.fail_load,'fixture load failure')
    local t={};self.macros[m.id]=t;self.tracks[#self.tracks+1]=t
  end,
  activate=function(self,id)self.chosen=id and assert(self.macros[id])end,
  chain=function(self,id)assert(self.macros[id]);return 'SHOW -1\n'end,
  save=function(self,m)
    if self.fail_save==m.id then return nil,'fixture save failure'end
    self.macros[m.id].saved=true;return true
  end},require('am.bank'))
bank.r.DeleteTrack=function(t)assert(t~=bank.chosen and t.saved);t.deleted=true end
local a=setmetatable({definition=Model.defaults(),project=project,selected_id='heavy',message='',data='/unused',tempo_factor=1,
  r={time_precise=function()return clock end,EnumProjects=function()return active end},loudness={},
  bank=bank,preview={playing=function()return false end,latency_track=function()end},
  explorer={set_transform=function()end,focus_list=function()calls.focus=true end},refresh_processing=function()end,
  measurement=function()return nil end,gain=function()return 0,'off'end},App)
local bar=Bar.new(a.r,a);a.bar=bar
for _,m in ipairs(a.definition.macros)do bank:add_macro(m)end
bank:activate(a.selected_id)
a.definition.macros[1].active=nil -- Legacy preset from a saved bank.
local function event(op,key,value,id)bar:dispatch('editor@'..J.encode{op=op,key=key,value=value,id=id or a.selected_id or 'raw'})end
bar:dispatch('edit');local state=Editor.state(a);assert(state.open and state.page==-1 and state.id=='heavy')
local fixture=J.decode(assert(U.read('tests/native-editor-state.json')))
assert(U.equal(state.values,fixture.values) and U.equal(state.presets,fixture.presets))
bar:dispatch('edit');assert(Editor.state(a).focus==2)
local original=U.copy(a.definition)
event('set','name','マイク 🎤 Test');event('set','pitch',-7.5);event('set','rate',.63);event('set','preserve',true)
event('set','gain',-3);event('set','normalize',true);event('set','metric','zwicker_p95');event('set','sones',12.5)
event('set','tail',2.5)
state=Editor.state(a);assert(state.dirty and state.values.name=='マイク 🎤 Test' and state.values.rate==.63 and state.values.preserve)
assert(state.values.tail==2.5 and a:preset_draft('heavy').export.tail_seconds==2.5)
for key,value in pairs{final=true,limiter=true,export_ceiling=-1.5}do
  assert(state.values[key]==nil and not pcall(event,'set',key,value))
end
assert(U.equal(a.definition,original),'Native editing prematurely saved the bank')
local draft=J.encode(a:preset_draft('heavy'))
for _,bad in ipairs{{'name',''},{'name',string.rep('a',129)},{'name','x\ny'},{'pitch',25},{'rate',0},{'preserve',1},{'metric','bogus'},{'sones',0},{'gain',13},{'tail',31},{'unknown',1}}do
  assert(not pcall(event,'set',bad[1],bad[2]));assert(J.encode(a:preset_draft('heavy'))==draft,'Invalid input poisoned the draft')
end
assert(not pcall(event,'set','gain',-12,'dark'));assert(J.encode(a:preset_draft('heavy'))==draft)
event('select',nil,'dark');assert(a.selected_id=='dark');event('select',nil,'heavy');assert(a:effective().name=='マイク 🎤 Test'and a:effective().source_transform.rate==.63)
bar:dispatch('editor:close');assert(not Editor.state(a));bar:dispatch('target:custom');assert(Editor.state(a).page==1 and a:effective().output_gain_db==-3)
-- Use the real bank save and preset creation paths with in-memory files.
local write=U.write
local ok,err=xpcall(function()
  local files={};U.write=function(path,text)files[path]=text;return true end
  local guid=0;a.r.genGuid=function()guid=guid+1;return 'preset-'..guid end
  for i=4,15 do
    local m=Model.macro('m'..i,'Preset '..i);a.definition.macros[i]=m;bank:add_macro(m)
  end
  event('new');local last=Model.find(a.definition,a.selected_id);assert(last.active==true)
  event('duplicate');local copy=Model.find(a.definition,a.selected_id);assert(copy.active==false)
  local copy_track=assert(bank.macros[copy.id]);assert(bank.chosen==copy_track)
  event('new');local extra=Model.find(a.definition,a.selected_id);assert(extra.active==false)
  assert(copy_track.deleted and not bank.macros[copy.id])
  local extra_track=assert(bank.macros[extra.id]);assert(bank.chosen==extra_track)
  bank.fail_save=extra.id
  assert(not pcall(event,'select',nil,'raw'))
  assert(a.selected_id==extra.id and bank.chosen==extra_track and not extra_track.deleted)
  bank.fail_save=nil
  event('ab');assert(not a.selected_id and extra_track.deleted and not bank.macros[extra.id])
  event('ab');assert(a.selected_id==extra.id and bank.chosen==bank.macros[extra.id] and bank.chosen~=extra_track)
  local full=bar:state()
  assert(#full.macros==16 and full.active=='raw' and #full.editor.presets==19 and full.editor.id==extra.id)
  assert(full.editor.presets[1].active and full.editor.presets[17].active and full.editor.presets[19].active==false)
  for i=19,25 do
    local preset=Model.macro('m'..i,'Preset '..i);preset.active=false;a.definition.macros[i]=preset
  end
  local function manager(op,id,value)bar:dispatch('manager@'..J.encode{op=op,id=id,value=value})end
  local function check_page(first,last,label,previous,has_next)
    local s=bar:state().manager
    assert(s.open and s.total_count==25 and s.active_count==16 and s.page==label)
    assert(s.previous==previous and s.next==has_next and #s.items==last-first+1)
    for i=first,last do
      local preset=a.definition.macros[i]
      assert(U.equal(s.items[i-first+1],{id=preset.id,label=preset.name,active=preset.active~=false}))
    end
  end
  assert(not full.manager);event('manager')
  check_page(1,10,'1–10 / 25',false,true)
  manager('page',nil,'next');check_page(11,20,'11–20 / 25',true,true)
  local saved=files[a.data..'/bank.json']
  manager('toggle',copy.id)
  assert(copy.active==false and a.selected_id==extra.id and files[a.data..'/bank.json']==saved)
  assert(bar:state().manager.notice=='Up to 16 presets can be active.' and bar:state().manager.active_count==16)
  assert(Editor.state(a).open and not a.editor_notice)
  manager('page',nil,'next');check_page(21,25,'21–25 / 25',true,false)
  manager('page',nil,'next');check_page(21,25,'21–25 / 25',true,false)
  manager('page',nil,'prev');manager('page',nil,'prev')
  manager('toggle','dark')
  assert(not bank.macros.dark and a.selected_id==extra.id and bar:state().manager.active_count==15 and not bar:state().manager.items[2].active)
  local before_failure=files[a.data..'/bank.json']
  bank.fail_load='dark'
  assert(not pcall(manager,'toggle','dark') and not pcall(event,'select',nil,'dark'))
  assert(Model.find(a.definition,'dark').active==false and a:preset_draft('dark').active==false)
  assert(files[a.data..'/bank.json']==before_failure and not bank.macros.dark)
  assert(a.selected_id==extra.id and bank.chosen==bank.macros[extra.id])
  bank.fail_load=nil
  manager('toggle','dark')
  assert(bank.macros.dark and bank.chosen==bank.macros[extra.id])
  assert(a.selected_id==extra.id and bar:state().manager.items[2].active and bar:state().manager.notice=='')
  event('select',nil,'heavy')
  manager('toggle','heavy')
  assert(not bank.macros.heavy and a.selected_id==nil and Editor.state(a).id=='raw' and #bar:state().macros==15)
  local heavy=Model.find(J.decode(files[a.data..'/bank.json']),'heavy')
  assert(heavy.active==false and heavy.name=='Heavy' and a:preset_draft('heavy').active==false)
  event('select',nil,extra.id);event('duplicate')
  assert(Model.find(a.definition,a.selected_id).active==true,'A duplicate can use the newly available slot')
  manager('toggle',a.selected_id)
  event('select',nil,'heavy');assert(a:effective().name=='マイク 🎤 Test' and bar:state().active=='raw')
  local heavy_track=bank.chosen
  manager('toggle','heavy')
  assert(bank.macros.heavy==heavy_track and bar:state().active=='heavy' and a:preset_draft('heavy').active==true and not a.editor_notice)
  active={};manager('toggle','heavy')
  assert(a.selected_id=='heavy' and bar:state().manager.items[1].active)
  manager('close');assert(not bar:state().manager and Editor.state(a).open)
  active=project
  event('manager');assert(bar:state().manager.open)
  manager('close');assert(not bar:state().manager)

  -- Quit still commits a sound draft after its FX have been saved and unloaded.
  local closing=setmetatable({definition=Model.defaults(),data='/closing',session='closing',
    bank={macros={},close=function()end},r={GetExtState=function()return ''end}},App)
  closing.definition.macros={U.copy(copy)}
  closing:preset_draft(copy.id).output_gain_db=-7
  closing:close()
  assert(Model.find(J.decode(files['/closing/bank.json']),copy.id).output_gain_db==-7)
  a:delete(copy.id);assert(not Model.find(a.definition,copy.id) and not bank.macros[copy.id])
end,debug.traceback)
U.write=write;assert(ok,err)
a.r.GetUserFileNameForRead=function()return true,'/tmp/test.RfxChain'end
a.import_chain=function(_,id,path)assert(id=='heavy' and path=='/tmp/test.RfxChain');calls.import=true end
a.bank.edit=function(_,id)assert(id=='heavy');calls.fx=true end
a.save_preset=function(_,id)assert(id=='heavy');calls.save=true end
a.revert_preset=function(_,id)assert(id=='heavy');calls.revert=true end
a.new_macro=function(_,id)calls[id and 'duplicate' or 'new']=true end
a.move=function(_,id,delta)assert(id=='heavy');calls[delta<0 and 'up' or 'down']=true end
for _,op in ipairs{'transport','play','ab','analyse'}do a[op]=function()calls[op]=true end end
for _,op in ipairs{'save','revert','fx','import','new','duplicate','up','down','play','replay','ab','analyse','focus'}do event(op)end
for _,op in ipairs{'save','revert','fx','import','new','duplicate','up','down','transport','play','ab','analyse','focus'}do assert(calls[op],op)end
assert(not pcall(event,'confirm_delete'));event('delete');assert(Editor.state(a).deleting);event('cancel_delete');assert(not Editor.state(a).deleting)
event('delete');event('select',nil,'dark');assert(not Editor.state(a).deleting);assert(not pcall(event,'confirm_delete'))
event('select',nil,'heavy');event('delete');a.delete=function(_,id)assert(id=='heavy');calls.delete=true end;event('confirm_delete');assert(calls.delete)
-- Project mismatch blocks editing but closing still works.
active={};local before=J.encode(a:preset_draft('heavy'));event('set','gain',-9);assert(before==J.encode(a:preset_draft('heavy')))
bar:dispatch('editor:close');assert(not Editor.state(a));active=project
-- Raw only saves normalization. Preserve Pitch stays a temporary transform.
a.ab=App.ab;event('select',nil,'raw');Editor.open(a);event('set','normalize',true);event('set','preserve',true)
assert(a:effective().source_transform.preserve_pitch and a:preset_draft('raw').normalization.enabled)
assert(not pcall(event,'set','name','Renamed raw') and not pcall(event,'set','gain',-3))
assert(not pcall(event,'set','tail',1))
event('set','reverse',true);assert(a:effective().source_transform.reverse and not a:preset_draft('raw').source_transform.reverse)
assert(a.definition.raw.normalization.enabled==false)
