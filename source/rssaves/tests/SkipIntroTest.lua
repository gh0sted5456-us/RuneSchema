-- Skip the opening cinematic: setting, settings path, both skip routes and the safe fallback.
local logs, notified, delays, threads = {}, {}, {}, 0
local mediaClass = {IsValid=function() return true end}
local skipFunction = {IsValid=function() return true end}
local findable = {["/Script/MediaAssets.MediaPlayer"]=mediaClass}
StaticFindObject=function(path) return findable[path] end
NotifyOnNewObject=function(class,callback) notified[class]=callback end
ExecuteWithDelay=function(delay,callback) delays[#delays+1]=delay; callback() end
ExecuteInGameThread=function(callback) threads=threads+1; callback() end
print=function(message) logs[#logs+1]=message end
local M=assert(loadfile(arg[1],"t",_ENV))()

-- The setting is on unless it says false.
assert(M.Enabled(nil) and M.Enabled("{}") and M.Enabled('{"SkipNewCharacterIntro": true}'))
assert(not M.Enabled('{\n  "PortableJson": true,\n  "SkipNewCharacterIntro": false\n}'))
assert(M.Enabled('{"OtherSkipNewCharacterIntro": false}')) -- Only the exact key counts.
assert(M.Enabled('{"SkipNewCharacterIntroX": false}'))
-- settings.json sits beside the scripts folder.
assert(M.SettingsPath("@D:\\Game\\ue4ss\\Mods\\J4SSaves\\scripts\\J4SSavesSkipIntro.lua")=="D:\\Game\\ue4ss\\Mods\\J4SSaves/settings.json")
assert(M.SettingsPath("@/x/Mods/J4SSaves/scripts/a.lua")=="/x/Mods/J4SSaves/settings.json" and M.SettingsPath("=stdin")==nil)

local function player(isMedia,seekResult)
    local p={sought=nil}
    p.IsValid=function() return true end
    p.IsA=function(_,class) return isMedia and class==mediaClass end
    p.GetDuration=function() return {Ticks=1234} end
    p.Seek=function(_,time) p.sought=time; return seekResult end
    return p
end
local function widget(p)
    local w={VideoPlayer=p,skipped=0}
    w.IsValid=function() return true end
    w.SkipIntro=function(self) assert(self==w); w.skipped=w.skipped+1 end
    return w
end

-- Installs on the intro widget class and plays the video to its end.
assert(M.Install() and notified[M.WidgetClass])
local video=player(true,true)
notified[M.WidgetClass](widget(video))
assert(delays[1]==250 and threads==1 and video.sought and video.sought.Ticks==1234)
assert(logs[#logs]:find("video played to its end",1,true))

-- The game's own switch is set on each new player controller and read back.
local commands, value = {}, 0
local library={IsValid=function() return true end}
library.ExecuteConsoleCommand=function(self,context,command,player)
    assert(self==library and context and player==nil); commands[#commands+1]=command
    value=tonumber(command:match(" (%d)$"))
end
library.GetConsoleVariableIntValue=function(_,name) assert(name==M.Variable); return value end
findable[M.SystemLibrary]=library
local controller={IsValid=function() return true end}
assert(notified[M.ControllerClass]); threads=0
notified[M.ControllerClass](controller)
assert(threads==1 and commands[1]=="Dom.SkipNarrativeIntro 1" and value==1)
assert(logs[#logs]:find("game's own setting",1,true))
-- Turning it off puts the game's value back; off when never switched sends nothing.
assert(M.SetNative(controller,false) and commands[2]=="Dom.SkipNarrativeIntro 0" and value==0)
assert(not M.SetNative(controller,false) and #commands==2)
-- A switch the game ignores (value stays 0) is reported, and the video route remains.
library.ExecuteConsoleCommand=function(_,_,command) commands[#commands+1]=command end
assert(not M.SetNative(controller,true) and logs[#logs]:find("skipping the video instead",1,true))
-- No system library: the same, without an error.
findable[M.SystemLibrary]=nil
assert(not M.SetNative(controller,true))
-- A controller that has already gone is left alone.
local before=#commands
notified[M.ControllerClass]({IsValid=function() return false end}); assert(#commands==before)

-- A confirmed skip function is preferred, and the video is left alone.
M.SkipFunctions={"/Script/Dominion.NarrativeIntroWidget:SkipIntro"}
findable["/Script/Dominion.NarrativeIntroWidget:SkipIntro"]=skipFunction
local other=player(true,true); local w=widget(other)
assert(M.Skip(w) and w.skipped==1 and other.sought==nil)
-- A listed function that does not exist falls through to the video.
findable["/Script/Dominion.NarrativeIntroWidget:SkipIntro"]=nil
local third=player(true,true); w=widget(third)
assert(M.Skip(w) and w.skipped==0 and third.sought)
M.SkipFunctions={}

-- Anything unexpected does nothing, so the player can still skip by hand.
assert(not M.Skip(widget(player(false,true))))
assert(logs[#logs]:find("press the skip key twice",1,true))
assert(not M.Skip(widget(player(true,false))))
assert(not M.Skip(widget(nil)))
local broken=widget(player(true,true)); broken.VideoPlayer.GetDuration=function() error("no duration") end
assert(not M.Skip(broken))
-- A widget that has already gone is left alone.
local gone=widget(player(true,true)); gone.IsValid=function() return false end
notified[M.WidgetClass](gone); assert(gone.VideoPlayer.sought==nil)
-- No intro class in this build: reported, nothing installed.
NotifyOnNewObject=function() error("class not found") end
assert(not M.Install() and logs[#logs]:find("unavailable",1,true))
-- RSSaves: RuneSchema's settings.ini [rssaves] value, supplied in settings.json form, decides.
RSSavesSettingsJson=function() return '{"SkipNewCharacterIntro": false}' end
assert(not M.Install() and logs[#logs]:find("off in settings",1,true))
RSSavesSettingsJson=function() error("settings unavailable") end
assert(not M.Install() and logs[#logs]:find("unavailable",1,true))
RSSavesSettingsJson=nil
print=function(message) io.stdout:write(message,"\n") end
print("SkipIntro: setting, path, game switch, skip function, play-to-end and safe fallback passed")
