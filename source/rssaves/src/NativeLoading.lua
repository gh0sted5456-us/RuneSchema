-- J4SSaves owns relaxed character loading. RuneSchema may already have applied the same policy.
local variable = "dom.PersistenceStrictMode"
local libraryPath = "/Script/Engine.Default__KismetSystemLibrary"
local last
local function report(message)
    if message ~= last then print("[RSSaves] Native loading: " .. message); last = message end
end
local function text(value)
    return type(value) == "string" and value or value:ToString()
end
local function relaxed(context)
    local ok, ready = pcall(function()
        local library = StaticFindObject(libraryPath)
        if not library or not library:IsValid() then return false end
        local value = text(library:GetConsoleVariableStringValue(variable)):lower()
        if value == "0" or value == "false" then
            report("relaxed persistence verified")
            return true
        end
        if value ~= "1" and value ~= "true" then
            report("strictness could not be verified; native failure status is retained")
            return false
        end
        local world = context
        if not world or not world:IsValid() then world = FindFirstOf("DominionPlayerControllerMenu") end
        if not world or not world:IsValid() then world = FindFirstOf("World") end
        if not world or not world:IsValid() then return false end
        library:ExecuteConsoleCommand(world, variable .. " 0", nil)
        value = text(library:GetConsoleVariableStringValue(variable)):lower()
        if value ~= "0" and value ~= "false" then
            report("relaxed persistence could not be applied; native failure status is retained")
            return false
        end
        report("relaxed persistence verified")
        return true
    end)
    if not ok then report("policy unavailable: " .. tostring(ready)); return false end
    return ready
end
for _, path in ipairs({
    "/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete",
    "/Script/Dominion.PersistenceSubsystem:OnPersistentStoreLoadPlayerResult",
    "/Script/Dominion.PersistenceSubsystem:LoadPlayerState",
    "/Script/Dominion.DominionPlayerControllerBase:Server_ReceiveLoadFromDisk"
}) do
    local fn = StaticFindObject(path)
    if fn and fn:IsValid() then
        local ok = pcall(RegisterHook, path, function(context)
            local got, object = pcall(function() return context:get() end)
            relaxed(got and object or nil)
        end)
        if not ok then report("native load policy hook unavailable: " .. path) end
    else report("native load policy binding unavailable: " .. path) end
end
-- Only bootstrap until a usable context appears. Load hooks recheck the policy after that.
if not relaxed(nil) then
    local ticks, timer = 0, nil
    timer = LoopInGameThreadWithDelay(250, function()
        ticks = ticks + 1
        if relaxed(nil) or ticks >= 40 then CancelDelayedAction(timer) end
    end)
end
