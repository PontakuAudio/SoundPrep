-- Startup dependency check. SoundPrep needs REAPER 7.35+, the SWS
-- extension and JS_ReaScriptAPI. When one is missing, the requirement
-- assert in app.lua is not a message a user can act on, so this runs
-- first: it names what is missing in plain words and offers one-button
-- routes to install it. SWS is not distributed through ReaPack, so it
-- always goes to its download page; JS_ReaScriptAPI is in ReaPack.
local M={}

-- Probe the same functions app.lua requires, per add-on: an old add-on
-- version can load yet lack a newer function, so every probe must exist.
local ADDONS={
  {id='sws',probes={'CF_CreatePreview','CF_PCM_Source_SetSectionInfo'},
   name='SWS Extension',url='https://www.sws-extension.org/'},
  {id='js',probes={'JS_Window_Find','JS_File_Stat','MediaExplorerGetLastPlayedFileInfo'},
   name='JS ReaScriptAPI',url='https://github.com/juliansader/ReaExtensions',
   reapack='js_ReaScriptAPI'},
}
local MIN_MAJOR,MIN_MINOR=7,35

local function addon(id)
  for _,a in ipairs(ADDONS) do if a.id==id then return a end end
end

-- Missing requirement ids in display order: 'reaper', then the add-ons.
function M.missing(r)
  local missing={}
  local major,minor=tostring(r.GetAppVersion()):match('^(%d+)%.(%d+)')
  major,minor=tonumber(major),tonumber(minor)
  if not major or major<MIN_MAJOR or (major==MIN_MAJOR and (minor or 0)<MIN_MINOR) then
    missing[#missing+1]='reaper'
  end
  for _,a in ipairs(ADDONS) do
    for _,probe in ipairs(a.probes) do
      if not r.APIExists(probe) then missing[#missing+1]=a.id break end
    end
  end
  return missing
end

-- Install actions for the missing set, in button order.
function M.actions(r,missing)
  local actions={}
  for _,id in ipairs(missing) do
    if id=='reaper' then
      actions[#actions+1]={kind='url',url='https://www.reaper.fm/download.php',
        label='Open the REAPER download page'}
    else
      local a=addon(id)
      if a.reapack and r.APIExists('ReaPack_BrowsePackages') then
        actions[#actions+1]={kind='reapack',filter=a.reapack,
          label='Open ReaPack and search for '..a.reapack}
      else
        actions[#actions+1]={kind='url',url=a.url,
          label='Open the download page for '..a.name}
      end
    end
  end
  return actions
end

-- Message-box plan for a missing set: the text, the MB type (0 = OK,
-- 4 = Yes/No, 3 = Yes/No/Cancel) and which action Yes and No run.
function M.dialog(r,missing)
  local lines={'SoundPrep could not start. It needs the following, which '
    ..(#missing>1 and 'are' or 'is')..' not installed yet:',''}
  for _,id in ipairs(missing) do
    lines[#lines+1]=id=='reaper' and '- REAPER 7.35 or later'
      or '- '..addon(id).name
  end
  lines[#lines+1]=''
  lines[#lines+1]='Install the missing item(s), restart REAPER, then run SoundPrep again.'
  local plan={text=table.concat(lines,'\n'),type=0}
  local actions=M.actions(r,missing)
  if #actions==1 then
    plan.type=4;plan.yes=actions[1]
    plan.text=plan.text..'\n\nYes: '..actions[1].label..'\nNo: Close'
  elseif #actions>=2 then
    plan.type=3;plan.yes=actions[1];plan.no=actions[2]
    plan.text=plan.text..'\n\nYes: '..actions[1].label
      ..'\nNo: '..actions[2].label..'\nCancel: Close'
  end
  return plan
end

local function run(r,action)
  if not action then return end
  if action.kind=='reapack' then
    pcall(r.ReaPack_BrowsePackages,action.filter)
  elseif action.kind=='url' then
    local os_name=r.GetOS()
    if os_name:match('Win') then os.execute('start "" "'..action.url..'"')
    elseif os_name:match('OSX') or os_name:match('mac') then os.execute('open "'..action.url..'"')
    else os.execute('xdg-open "'..action.url..'"') end
  end
end

-- True when every requirement is present. Otherwise shows the guidance
-- dialog, runs the chosen install action, and returns false so the
-- caller aborts startup before any requirement assert can fire.
function M.present(r)
  local missing=M.missing(r)
  if #missing==0 then return true end
  local plan=M.dialog(r,missing)
  local answer=r.ShowMessageBox(plan.text,'SoundPrep',plan.type)
  if answer==6 then run(r,plan.yes) elseif answer==7 then run(r,plan.no) end
  return false
end

return M
