-- Runs the probe against mock objects: every line it should log appears, and nothing is written.
local printed={};print=function(text) printed[#printed+1]=text end
local writes=0
local function object(name,fields)
    local o={name=name};for k,v in pairs(fields or {}) do o[k]=v end
    return setmetatable(o,{__index={GetFullName=function(self) return self.name end,IsValid=function() return true end},
        __newindex=function(t,k,v) writes=writes+1 rawset(t,k,v) end})
end
local function str(s) return {ToString=function() return s end} end
local function array(items) return {GetArrayNum=function() return #items end,ForEach=function(_,fn) for i,v in ipairs(items) do fn(i,{get=function() return v end}) end end} end
local function map(n) return {ForEach=function(_,fn) for i=1,n do fn(i,i) end end} end
local attack=object("SkillData /Game/Skills/DA_Attack.DA_Attack",{PersistenceID=str("4zYU"),InternalName=str("attack"),SkillType=3,MaxLevel=99})
local fishing=object("SkillData /Fishing/DA_Fishing.DA_Fishing",{PersistenceID=str("fish"),InternalName=str("fishing"),SkillType=16,MaxLevel=99})
local subsystem=object("SkillSubsystem /Engine/Transient.SkillSubsystem_0",{PersistenceIDToDataMap=map(2),InternalNameToDataMap=map(2),NetIdToData=array({attack,fishing}),DataToNetIdMap=map(2)})
local order=object("SkillOrderData /Game/UI/DA_SkillOrder",{SkillOrder=array({3,16})})
local component=object("BP_Components_Skill_C /Game/Player.Skill",{Skills=array({{CurrentXP=1014415,SkillData=attack},{CurrentXP=0,SkillData=fishing}}),XPBatches=map(0),SkillsToXPModifierAttributes=map(1),DefaultAttackSkill=attack,SkillArray_RemoveAfterCert=array({attack})})
local defence=object("SkillData /Game/Skills/DeprecatedSkills/SKILL_Defence.SKILL_Defence",{PersistenceID=str("JOeG"),InternalName=str("skill_defence"),SkillType=6,MaxLevel=50,bSoftDeleted=true,MinorPerkConfigs=array({})})
FindAllOf=function(name) return ({SkillData={attack,fishing,defence},SkillOrderData={order},SkillComponent={component}})[name] end
FindFirstOf=function(name) if name=="SkillSubsystem" then return subsystem end end
local Probe=dofile("tools/skill-probe/RuneSchemaSkillProbe/Scripts/main.lua")
Probe.Registry();Probe.Retired();Probe.Components("test");Probe.Components("again")
local all=table.concat(printed)
local function has(s) if not all:find(s,1,true) then error("missing: "..s) end end
has("SkillData objects: 3");has("Retired SkillData /Game/Skills/DeprecatedSkills/SKILL_Defence.SKILL_Defence id=JOeG internal=skill_defence SkillType=6 MaxLevel=50 bSoftDeleted=true MigrationDataAsset=<none> MinorPerkConfigs=0");local _,retired=all:gsub("Retired ",""); assert(retired==1,"only retired skills are listed as retired");has("id=4zYU internal=attack SkillType=3 MaxLevel=99");has("PersistenceIDToDataMap=2 InternalNameToDataMap=2 NetIdToData=2 DataToNetIdMap=2")
has("NetId 2 -> SkillData /Fishing/DA_Fishing.DA_Fishing id=fish");has("SkillOrderData /Game/UI/DA_SkillOrder: [3,16]");has("SkillPerkSubsystem: not found yet")
has("(test): 2 records, XPBatches=0, modifiers=1");has("[1] XP=1014415 SkillData /Game/Skills/DA_Attack");has("SkillArray_RemoveAfterCert: 1")
local _,repeats=all:gsub("SkillComponent BP_Components_Skill_C",""); assert(repeats==1,"an unchanged component is logged once")
-- Combat-event finder: matching native functions and every function of a matching Blueprint class are hooked.
local hooks={}
RegisterHook=function(path,fn) hooks[path]=fn end
local function fname(n) return {GetFName=function() return {ToString=function() return n end} end} end
local function class(path,functions) return object(path,{ForEachFunction=function(_,cb) for _,n in ipairs(functions) do cb(fname(n)) end end}) end
local combat=class("Class /Script/Dominion.CombatComponent",{"OnBlockSuccess","Tick","Server_ParryAttack"})
local other=class("Class /Script/Engine.Actor",{"BlockInput"})
local ability=class("BlueprintGeneratedClass /Game/Abilities/GA_Block.GA_Block_C",{"K2_ActivateAbility"})
local previousFind=FindAllOf
FindAllOf=function(name) if name=="Class" then return {combat,other} elseif name=="BlueprintGeneratedClass" then return {ability} end return previousFind(name) end
Probe.WatchCombatFunctions()
assert(hooks["/Script/Dominion.CombatComponent:OnBlockSuccess"] and hooks["/Script/Dominion.CombatComponent:Server_ParryAttack"],"matching native functions are watched")
assert(not hooks["/Script/Dominion.CombatComponent:Tick"] and not hooks["/Script/Engine.Actor:BlockInput"],"other functions and engine classes are not watched")
assert(hooks["/Game/Abilities/GA_Block.GA_Block_C:K2_ActivateAbility"],"every function of a block ability is watched")
hooks["/Script/Dominion.CombatComponent:OnBlockSuccess"]({get=function() return combat end})
all=table.concat(printed)
has("Called /Script/Dominion.CombatComponent:OnBlockSuccess on Class /Script/Dominion.CombatComponent (#1)");has("Combat-event finder: watching 3 functions")
assert(writes==0,"the probe must not write to game objects")
print("SkillProbe: registry, menu order, records and read-only behaviour passed")
io.stdout:write(printed[#printed])
