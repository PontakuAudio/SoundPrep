-- Bar button membership is saved in the bank independently of the editor draft.
local J=require('am.json')
local Model=require('am.model')
local page_size=require('am.native_contract').bar.manager_page_size
local M={}

local function page_index(app,requested)
  local last=math.max(0,math.ceil(#app.definition.macros/page_size)-1)
  return math.max(0,math.min(requested or 0,last))
end

function M.state(app)
  local presets=app.definition.macros
  local page=page_index(app,app.manager_panel_page)
  app.manager_panel_page=page
  local first=page*page_size+1
  local last=math.min(first+page_size-1,#presets)
  local items=J.array{}
  for i=first,last do
    local preset=presets[i]
    items[#items+1]={id=preset.id,label=preset.name,active=preset.active~=false}
  end
  return {open=app.manager_panel_open==true,notice=app.manager_panel_notice or '',
    total_count=#presets,active_count=Model.active_count(app.definition),items=items,
    previous=page>0,next=last<#presets,page=last>0 and ('%d–%d / %d'):format(first,last,#presets) or ''}
end

function M.dispatch(app,command,paused)
  local event=J.decode(command:sub(9))
  assert(type(event)=='table','Invalid preset manager command')
  if event.op=='close' then app.manager_panel_open=false;return end
  if paused or not app.manager_panel_open then return end
  if event.op=='toggle' then
    local preset=Model.find(app.definition,event.id)
    if not preset then return end -- A queued click may outlive its preset.
    local ok,reason=app:set_macro_active(preset.id,preset.active==false)
    app.manager_panel_notice=ok==false and reason or nil
  elseif event.op=='page' then
    assert(event.value=='next' or event.value=='prev','Invalid preset manager page')
    local delta=event.value=='next' and 1 or -1
    app.manager_panel_page=page_index(app,(app.manager_panel_page or 0)+delta)
    app.manager_panel_notice=nil
  else error('Unknown preset manager command') end
end

return M
