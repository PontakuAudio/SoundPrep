local Deps=require('am.deps')
local function env(version,apis)
  return {GetAppVersion=function() return version end,
    APIExists=function(name) return apis[name]==true end}
end
local FULL={CF_CreatePreview=true,CF_PCM_Source_SetSectionInfo=true,
  JS_Window_Find=true,JS_File_Stat=true,MediaExplorerGetLastPlayedFileInfo=true}
-- Everything present: nothing missing, on the minimum and newer versions.
assert(#Deps.missing(env('7.35',FULL))==0)
assert(#Deps.missing(env('7.86',FULL))==0)
assert(#Deps.missing(env('8.0',FULL))==0)
-- Both add-ons missing, in display order.
local m=Deps.missing(env('7.86',{}))
assert(#m==2 and m[1]=='sws' and m[2]=='js')
-- An old REAPER is reported first; each add-on is probed independently.
m=Deps.missing(env('7.20',FULL))
assert(#m==1 and m[1]=='reaper')
m=Deps.missing(env('7.86',{JS_Window_Find=true,JS_File_Stat=true,
  MediaExplorerGetLastPlayedFileInfo=true}))
assert(#m==1 and m[1]=='sws')
-- An add-on that loads but lacks one required function still counts as
-- missing (an old JS_ReaScriptAPI has JS_Window_Find but no JS_File_Stat).
local OLDJS={CF_CreatePreview=true,CF_PCM_Source_SetSectionInfo=true,
  JS_Window_Find=true,MediaExplorerGetLastPlayedFileInfo=true}
m=Deps.missing(env('7.86',OLDJS))
assert(#m==1 and m[1]=='js')
-- With ReaPack available the JS action searches ReaPack, while SWS
-- always goes to its download page; Yes takes the first, No the second.
local plan=Deps.dialog(env('7.86',{ReaPack_BrowsePackages=true}),{'sws','js'})
assert(plan.type==3 and plan.yes.kind=='url'
  and plan.yes.url=='https://www.sws-extension.org/'
  and plan.no.kind=='reapack' and plan.no.filter=='js_ReaScriptAPI')
assert(plan.text:find('SWS Extension',1,true)
  and plan.text:find('JS ReaScriptAPI',1,true)
  and plan.text:find('restart REAPER',1,true))
-- Without ReaPack, JS falls back to its download page behind a Yes/No box.
plan=Deps.dialog(env('7.86',{}),{'js'})
assert(plan.type==4 and plan.yes.kind=='url')
-- An old REAPER alone offers the REAPER download page.
plan=Deps.dialog(env('7.20',{}),{'reaper'})
assert(plan.type==4 and plan.yes.url=='https://www.reaper.fm/download.php')
assert(plan.text:find('REAPER 7.35 or later',1,true))
