local hooks, logs, timers = {}, {}, {}
local mode, writes, context = "1", 0, nil
local valid = {IsValid=function() return true end}
local library = {
    IsValid=function() return true end,
    GetConsoleVariableStringValue=function(_, key) assert(key=="dom.PersistenceStrictMode"); return mode end,
    ExecuteConsoleCommand=function(_, object, command, player)
        assert(object==valid and command=="dom.PersistenceStrictMode 0" and player==nil)
        writes=writes+1; mode="0"
    end
}
StaticFindObject=function(path) return path:find("Default__KismetSystemLibrary",1,true) and library or valid end
FindFirstOf=function(name) assert(name=="DominionPlayerControllerMenu" or name=="World"); return name=="DominionPlayerControllerMenu" and context or nil end
RegisterHook=function(path,callback) hooks[path]=callback end
LoopInGameThreadWithDelay=function(delay,callback) assert(delay==250);timers[1]=callback;return 42 end
local cancelled=0
CancelDelayedAction=function(id) assert(id==42);cancelled=cancelled+1 end
print=function(message) logs[#logs+1]=message end
assert(loadfile(arg[1],"t",_ENV))()
assert(writes==0 and #timers==1)
context=valid;timers[1]()
assert(writes==1 and mode=="0" and cancelled==1)
local parameter={get=function() return valid end}
local count=0
for _,hook in pairs(hooks) do hook(parameter);count=count+1 end
assert(count==4 and writes==1) -- coexists with a RuneSchema policy that is already relaxed
mode="1";hooks["/Script/Dominion.PersistenceSubsystem:LoadPlayerState"](parameter)
assert(writes==2 and mode=="0")
mode="unknown";hooks["/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete"](parameter)
assert(writes==2 and mode=="unknown")
mode="1";library.ExecuteConsoleCommand=function() error("world unavailable") end
hooks["/Script/Dominion.PersistenceSubsystem:LoadPlayerState"](parameter)
assert(mode=="1")
io.write("PASS relaxed loading before native reads, reset handling, existing RuneSchema policy and unavailable bindings\n")
