-- RuneSchema skill probe 1 (read-only). Run only on an isolated test copy of the game.
-- Logs how the game fills each character's skill list, so the skill registry can follow the same path.
-- It reads objects and logs; it never writes a property, calls a mutating function or touches a save.
local Probe = {}
local Tag = "[SkillProbe] "
local Logged = {}

local function log(text) print(Tag .. text .. "\n") end
local function safe(fn, fallback)
    local ok, value = pcall(fn)
    if ok then return value end
    return fallback
end
local function full(object)
    return safe(function() return object:GetFullName() end, "<unreadable>")
end
local function valid(object)
    return object ~= nil and safe(function() return object:IsValid() end, false)
end
local function text(value)
    if value == nil then return "" end
    if type(value) == "string" or type(value) == "number" or type(value) == "boolean" then return tostring(value) end
    return safe(function() return value:ToString() end, "<?>")
end
local function count(container)
    if container == nil then return -1 end
    local n = safe(function() return container:GetArrayNum() end, nil)
    if n then return n end
    local total = 0
    local ok = pcall(function() container:ForEach(function() total = total + 1 end) end)
    return ok and total or -1
end

-- One line per SkillData: identity, enum value and level cap.
local function describeSkill(skill)
    if not valid(skill) then return "<none>" end
    local id = text(safe(function() return skill.PersistenceID end))
    local internal = text(safe(function() return skill.InternalName end))
    local kind = safe(function() return skill.SkillType end, "?")
    local maximum = safe(function() return skill.MaxLevel end, "?")
    return string.format("%s id=%s internal=%s SkillType=%s MaxLevel=%s", full(skill), id, internal, tostring(kind), tostring(maximum))
end

function Probe.Registry()
    local skills = safe(function() return FindAllOf("SkillData") end, nil) or {}
    log(string.format("SkillData objects: %d", #skills))
    for _, skill in ipairs(skills) do log("  " .. describeSkill(skill)) end
    for _, name in ipairs({"SkillSubsystem", "SkillPerkSubsystem"}) do
        local subsystem = safe(function() return FindFirstOf(name) end, nil)
        if valid(subsystem) then
            log(string.format("%s %s: PersistenceIDToDataMap=%d InternalNameToDataMap=%d NetIdToData=%d DataToNetIdMap=%d", name, full(subsystem),
                count(safe(function() return subsystem.PersistenceIDToDataMap end)), count(safe(function() return subsystem.InternalNameToDataMap end)),
                count(safe(function() return subsystem.NetIdToData end)), count(safe(function() return subsystem.DataToNetIdMap end))))
            local ids = safe(function() return subsystem.NetIdToData end)
            if ids then pcall(function() ids:ForEach(function(index, element)
                log(string.format("    NetId %d -> %s", index, describeSkill(safe(function() return element:get() end))))
            end) end) end
        else log(name .. ": not found yet") end
    end
    for _, order in ipairs(safe(function() return FindAllOf("SkillOrderData") end, nil) or {}) do
        local values = {}
        pcall(function() order.SkillOrder:ForEach(function(_, element) values[#values + 1] = tostring(safe(function() return element:get() end, "?")) end) end)
        log(string.format("SkillOrderData %s: [%s]", full(order), table.concat(values, ",")))
    end
end

-- Why a skill is retired: soft-delete flag, migration target, perks and XP hooks it still carries.
local function describeRetirement(skill)
    local migration = safe(function() return skill.MigrationDataAsset end)
    local damage = safe(function() return skill.DamageXPEvent end)
    return string.format("bSoftDeleted=%s MigrationDataAsset=%s MinorPerkConfigs=%d DamageXPEvent=%s TrimmedCapeRecipe=%s",
        tostring(safe(function() return skill.bSoftDeleted end, "?")),
        valid(migration) and full(migration) or "<none>",
        count(safe(function() return skill.MinorPerkConfigs end)),
        damage ~= nil and text(safe(function() return damage.RowName end, damage)) or "<none>",
        valid(safe(function() return skill.TrimmedCapeRecipe end)) and full(skill.TrimmedCapeRecipe) or "<none>")
end

function Probe.Retired()
    for _, skill in ipairs(safe(function() return FindAllOf("SkillData") end, nil) or {}) do
        local isRetired = safe(function() return skill.bSoftDeleted end, false) or valid(safe(function() return skill.MigrationDataAsset end))
            or full(skill):find("/DeprecatedSkills/", 1, true) ~= nil
        if isRetired then log("Retired " .. describeSkill(skill) .. " " .. describeRetirement(skill)) end
    end
end

-- The character's records: order, XP and which SkillData each points at.
function Probe.Component(component, reason)
    if not valid(component) then return end
    local lines = {}
    local skills = safe(function() return component.Skills end)
    pcall(function() skills:ForEach(function(index, element)
        local record = element:get()
        lines[#lines + 1] = string.format("    [%d] XP=%s %s", index, tostring(safe(function() return record.CurrentXP end, "?")), describeSkill(safe(function() return record.SkillData end)))
    end) end)
    local key = full(component) .. "|" .. table.concat(lines, "\n")
    if Logged[key] then return end
    Logged[key] = true
    log(string.format("SkillComponent %s (%s): %d records, XPBatches=%d, modifiers=%d, DefaultAttackSkill=%s", full(component), reason, #lines,
        count(safe(function() return component.XPBatches end)), count(safe(function() return component.SkillsToXPModifierAttributes end)),
        describeSkill(safe(function() return component.DefaultAttackSkill end))))
    for _, line in ipairs(lines) do log(line) end
    local listed = safe(function() return component.SkillArray_RemoveAfterCert end)
    if listed then
        local names = {}
        pcall(function() listed:ForEach(function(_, element) names[#names + 1] = describeSkill(safe(function() return element:get() end)) end) end)
        log(string.format("  SkillArray_RemoveAfterCert: %d", #names))
        for _, name in ipairs(names) do log("    " .. name) end
    end
end

-- Each player's per-skill perk state: which perks the game attached to each skill. Mod perks that enrolled but
-- are missing here explain an empty perk list in the Skills panel.
local PerkStatesLogged = {}
function Probe.PerkStates(reason)
    for _, component in ipairs(safe(function() return FindAllOf("SkillPerkComponent") end, nil) or {}) do
        if valid(component) then
            local lines = {}
            pcall(function() component.SkillPerkRuntimeStates:ForEach(function(index, element)
                local state = element:get()
                local perks, active = {}, 0
                pcall(function() state.Perks:ForEach(function(_, perk)
                    local value = perk:get()
                    local data = safe(function() return value.PerkData end, nil)
                    perks[#perks + 1] = full(valid(data) and data or value):match("[^/.]+$") or "?"
                end) end)
                active = count(safe(function() return state.ActivePerkDatas end))
                lines[#lines + 1] = string.format("    [%d] %s perks=%d active=%d: %s", index, describeSkill(safe(function() return state.AssociatedSkill end)),
                    #perks, active, table.concat(perks, ","))
            end) end)
            local key = full(component) .. "|" .. table.concat(lines, "\n")
            if not PerkStatesLogged[key] then
                PerkStatesLogged[key] = true
                log(string.format("SkillPerkComponent %s (%s): %d skill states, MaxActivePerks=%s", full(component), reason, #lines,
                    tostring(safe(function() return component.MaxActivePerks end, "?"))))
                for _, line in ipairs(lines) do log(line) end
            end
        end
    end
end

function Probe.Components(reason)
    for _, component in ipairs(safe(function() return FindAllOf("SkillComponent") end, nil) or {}) do Probe.Component(component, reason) end
end

-- Combat-event finder: list game functions about blocking, parrying or XP, hook them read-only and log each call.
-- The Skills loader needs the one that fires on a successful block to award Defence XP.
local Watched = {}
local WatchPattern = { "Block", "Parry", "Guard", "Deflect", "Xp", "XP" }
local WatchLimit = 150
local function watchedName(name)
    for _, word in ipairs(WatchPattern) do if name:find(word, 1, true) then return true end end
    return false
end
function Probe.WatchCombatFunctions()
    local listed = 0
    -- UE4SS v4 returns nothing from UClass:ForEachFunction in Lua, so scan every UFunction and split its path.
    -- Native game classes: watch matching function names. Blueprint classes (abilities such as a block ability):
    -- watch every function of a class whose own name matches.
    for _, fn in ipairs(safe(function() return FindAllOf("Function") end, nil) or {}) do
        local path = full(fn):match("^Function (.+)$")
        local classPath, name = (path or ""):match("^([^:]+):([^:]+)$")
        if classPath then
            local native = classPath:find("^/Script/Dominion%.") ~= nil
            local wholeClass = not classPath:find("^/Script/") and watchedName(classPath:match("[^/.]+$") or "")
            if listed < WatchLimit and not Watched[path] and ((native and watchedName(name)) or wholeClass) then
                Watched[path] = 0
                listed = listed + 1
                local ok = pcall(RegisterHook, path, function(self)
                    Watched[path] = Watched[path] + 1
                    if Watched[path] <= 20 then
                        log(string.format("Called %s on %s (#%d)", path, full(safe(function() return self:get() end)), Watched[path]))
                    end
                end)
                log(string.format("Watching %s%s", path, ok and "" or " (hook refused)"))
            end
        end
    end
    log(string.format("Combat-event finder: watching %d functions (limit %d)", listed, WatchLimit))
end

function Probe.Install()
    log("read-only probe loaded; logs SkillData, subsystems, menu order and every character's skill records")
    pcall(NotifyOnNewObject, "/Script/Dominion.SkillComponent", function(component)
        -- Right after construction the array is usually empty; the later passes show when it fills and from what.
        Probe.Component(component, "constructed")
        for _, delay in ipairs({250, 2000, 8000}) do
            pcall(ExecuteInGameThreadWithDelay, delay, function() Probe.Component(component, "after " .. delay .. " ms") end)
        end
    end)
    pcall(RegisterHook, "/Script/Dominion.SkillComponent:OnRep_Skills", function(self) Probe.Component(self:get(), "OnRep_Skills") end)
    local passes = 0
    pcall(LoopAsync, 10000, function()
        passes = passes + 1
        pcall(ExecuteInGameThread, function()
            if passes == 1 or passes % 6 == 0 then Probe.Registry(); Probe.Retired() end
            -- Game classes are all loaded by the main menu; install the finder once.
            if passes == 3 then Probe.WatchCombatFunctions() end
            Probe.Components("periodic")
            Probe.PerkStates("periodic")
        end)
        return passes >= 360 -- stop after an hour
    end)
end

if type(NotifyOnNewObject) == "function" then Probe.Install() end
return Probe
