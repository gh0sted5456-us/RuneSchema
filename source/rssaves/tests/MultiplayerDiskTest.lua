-- The script observes the game result without requiring an unlock ticket.
local entry = assert(arg[1])
for _, lane in ipairs({"steam", "gamepass"}) do
    local hooks, events = {}, {}
    local c = {localPlayer=true}
    function c:IsValid() return true end
    function c:IsLocalController() return self.localPlayer end
    function c:GetFullName() return "Controller /Game/Maps/World/L_World.Controller" end
    function c:GetCharacterSaveSlot() return {DisplaySlotName="slot"} end
    local ctx, slot = {get=function() return c end}, {get=function() return c:GetCharacterSaveSlot() end}
    local env = setmetatable({
        require=function() return {Install=function() end} end,
        J4SRuntimeLane=function() return lane end,
        J4SGamePassSaveResult=function(_,result) table.insert(events,result) return "ok" end,
        J4SPreviewPrepare=function() return "ready" end,
        J4SPreviewComplete=function(_,_,result) table.insert(events,result) return "ok" end,
        RegisterHook=function(name, pre, post)
            local key = name:match(":(.+)$")
            assert(not hooks[key])
            hooks[key] = {pre, post}
        end,
    }, {__index=_G})
    assert(loadfile(entry,"t",env))()
    if lane=="gamepass" then assert(not hooks.Client_LoadFromDisk and not hooks.Client_SaveToDisk) end
    for _,result in ipairs({0,1}) do
        if lane=="steam" then hooks.Client_SaveToDisk[1](ctx) end
        hooks.Server_ClientSaveToDiskResult[2](ctx,nil,slot,{get=function() return result end})
    end
    assert(#events==2 and events[1]==0 and events[2]==1)
    c.localPlayer=false
    hooks.Server_ClientSaveToDiskResult[2](ctx,nil,slot,{get=function() return 1 end})
    assert(#events==2)
end
print("Native save callbacks verified on Steam and Game Pass")
