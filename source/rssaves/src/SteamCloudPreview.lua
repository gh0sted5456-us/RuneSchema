if type(J4SRuntimeLane) ~= "function" then
    print("[J4SSaves] Native module unavailable")
    return
end

require("J4SSavesNativeLoading")
require("J4SSavesBlueprintSections")
print("[J4SSaves] Blueprint section API registered")
do
    local ok, problem = pcall(function() require("J4SSavesSkipIntro").Install() end)
    if not ok then print("[J4SSaves] Opening cinematic: unavailable: " .. tostring(problem)) end
end

local lane = J4SRuntimeLane()
if lane == "gamepass" and type(J4SGamePassImportPending) == "function" and J4SGamePassImportPending() then
    local timer
    local ticks = 0
    local function tryImport()
        local menu = FindFirstOf("DominionPlayerControllerMenu")
        if not menu or not menu:IsValid() then
            for _, candidate in ipairs(FindAllOf("DominionPlayerControllerBase") or {}) do
                if candidate:IsValid() and candidate:IsLocalController() and
                   candidate:GetFullName():find("/Game/Maps/L_FrontEnd", 1, true) then
                    menu = candidate
                    break
                end
            end
        end
        if not menu or not menu:IsValid() or not menu:IsLocalController() or
           not menu:GetFullName():find("/Game/Maps/L_FrontEnd", 1, true) then return end
        local importer = StaticFindObject("/Script/Dominion.Default__PersistenceUtilities")
        if not importer or not importer:IsValid() then return end
        local persistence = menu.PersistenceSubsystem
        if not persistence or not persistence:IsValid() then return end
        local path = persistence:GetFullName():match("^%S+ (.+)$")
        if not path then return end
        local status, detail = J4SPrepareGamePassImport(path)
        if status == "waiting" then return end
        CancelDelayedAction(timer)
        if status == "blocked" then
            print("[J4SSaves] Xbox import blocked. " .. detail)
            return
        end
        local count = importer:ImportCharacterSaves(menu, detail)
        print("[J4SSaves] Native Xbox importer processed " .. tostring(count) .. " character(s). Check WinGdkPreview.log for readback confirmation.")
    end
    timer = LoopInGameThreadWithDelay(500, function()
        ticks = ticks + 1
        if ticks > 360 then
            CancelDelayedAction(timer)
            print("[J4SSaves] Xbox import is still queued. The native roster could not be verified.")
        elseif ticks >= 15 then
            local ok, reason = pcall(tryImport)
            if not ok then
                CancelDelayedAction(timer)
                print("[J4SSaves] Xbox import stopped. " .. tostring(reason))
            end
        end
    end)
end
if lane == "gamepass" and type(J4SGamePassSaveResult) == "function" then
    -- The game's own disk result for a local gameplay character. J4SSaves records a save receipt
    -- only for the single closed Xbox update it staged for that character, and only on success.
    local lastReceipt
    RegisterHook("/Script/Dominion.DominionPlayerControllerBase:Server_ClientSaveToDiskResult", function() end,
        function(context, _, _, result)
            local ok, status = pcall(function()
                local controller = context:get()
                if not controller:IsValid() or not controller:IsLocalController() then return end
                local controllerPath = controller:GetFullName():match("^%S+ (.+)$")
                if not controllerPath or not controllerPath:find("/Game/Maps/World/", 1, true) then return end
                return J4SGamePassSaveResult(controllerPath, result:get())
            end)
            local text = ok and status or ("no receipt: " .. tostring(status))
            if text and text ~= lastReceipt then
                print("[J4SSaves] Game Pass save receipt: " .. text)
                lastReceipt = text
            end
        end)
end
if lane ~= "steam" then
    print("[J4SSaves] Runtime lane: " .. lane)
    return
end

if type(J4SPreviewPrepare) ~= "function" or type(J4SPreviewComplete) ~= "function" then
    print("[J4SSaves] Steam native-slot preview unavailable")
    return
end

local pc = "/Script/Dominion.DominionPlayerControllerBase:"
local prepared
local loadedSlots = {}
local lastStatus
local function report(status)
    if status ~= lastStatus then
        print("[J4SSaves] Steam native-slot preview: " .. status)
        lastStatus = status
    end
end

local function path(context)
    local controller = context:get()
    if not controller:IsValid() or not controller:IsLocalController() then return end
    return controller:GetFullName():match("^%S+ (.+)$"), controller
end

local function slotName(slot)
    local name = slot.DisplaySlotName
    return type(name) == "string" and name or name:ToString()
end

local function guarded(callback)
    return function(...)
        local ok = pcall(callback, ...)
        if not ok then
            prepared = nil
            report("game save callback unavailable")
        end
    end
end

if type(J4SPreviewImport) == "function" then
    RegisterHook("/Script/Dominion.PersistentStoreLocalPlayer:OnLoadingComplete", guarded(function(_, _, success, _, payload)
        if success:get() ~= true then return end
        local bytes = payload:get()
        if type(bytes) ~= "string" then bytes = bytes:ToString() end
        local status = J4SPreviewImport(bytes, #bytes)
        if status ~= "" then report(status) end
    end))
end

RegisterHook(pc .. "Client_LoadFromDisk", guarded(function(context, _, slot)
    local controllerPath = path(context)
    if controllerPath then loadedSlots[controllerPath] = slotName(slot:get()) end
end))

RegisterHook(pc .. "Client_SaveToDisk", guarded(function(context)
    local controllerPath, controller = path(context)
    if not controllerPath or not controllerPath:find("/Game/Maps/World/", 1, true) then return end
    prepared = nil
    local available, name = pcall(function() return slotName(controller:GetCharacterSaveSlot()) end)
    if not available or not name or name == "" then name = loadedSlots[controllerPath] end
    if not name then report("local character slot unavailable"); return end
    local status = J4SPreviewPrepare(controllerPath, name)
    if status == "ready" then
        prepared = controllerPath
    else
        report(status)
    end
end))

RegisterHook(pc .. "Server_ClientSaveToDiskResult", function() end, guarded(function(context, _, slot, result)
    local controllerPath = path(context)
    if not prepared or prepared ~= controllerPath then return end
    prepared = nil
    report(J4SPreviewComplete(controllerPath, slotName(slot:get()), result:get()))
end))
report("active")
