-- RuneSchemaMap Lua wrapper: builds valid registry requests under the mod's own name.
-- Usage: lua map-registry.lua <path to source/raw/include/Runtime/MapRegistryLua.h>
local header = assert(io.open(assert(arg[1], "header path required"), "rb")):read("a")
local prelude = assert(header:match('R"lua%((.-)%)lua"'), "prelude not found")

local sent = {}
function RuneSchemaMapExchange(text)
  sent[#sent + 1] = text
  if text:find('"Op":"RemoveArea"', 1, true) then return '{"Accepted":false,"Error":"no such area"}' end
  return '{"Accepted":true}'
end
assert(load("return function(...) " .. prelude .. " end"))()("Sky Isles")

local ok, err = RuneSchemaMap.RegisterArea({ Id = "Isle", Title = 'Say "hi"' .. string.char(92) .. "x", Min = { 1, 2 }, Max = { 3.5, -4 }, Overview = false })
assert(ok, err)
local removed, why = RuneSchemaMap.RemoveArea("Isle")
assert(not removed and why == "no such area", tostring(why))
assert(RuneSchemaMap.RegisterMarkers({ { Id = "A", Location = { 1, 2, 3 } } }))
assert(RuneSchemaMap.Clear())
local bad, problem = RuneSchemaMap.RegisterMarker({ Id = "Fn", Location = { 1, 2 }, Callback = print })
assert(not bad and problem:find("function", 1, true), tostring(problem))
assert(type(RuneSchemaMap.Read()) == "string")
assert(type(RuneSchemaMap.FindRegion("SkyIsle")) == "string")
assert(type(RuneSchemaMap.RegionAt(560000, -100000)) == "string")

assert(#sent == 7, "expected 7 requests, got " .. #sent)
assert(sent[5]:find('"Op":"Read"', 1, true))
assert(sent[6]:find('"Op":"FindRegion"', 1, true) and sent[6]:find('"Query":"SkyIsle"', 1, true))
assert(sent[7]:find('"Op":"RegionAt"', 1, true) and sent[7]:find('"X":560000', 1, true))
assert(sent[1]:find('"Owner":"Sky Isles"', 1, true) and sent[1]:find('"Op":"RegisterArea"', 1, true))
assert(sent[1]:find('Say \\u0022hi\\u0022\\u005cx', 1, true), sent[1])
assert(sent[1]:find('"Overview":false', 1, true) and sent[1]:find('"Max":[3.5,-4]', 1, true))
assert(sent[2]:find('"Body":"Isle"', 1, true))
assert(sent[3]:find('"Body":[{', 1, true))
print("PASS: RuneSchemaMap encodes areas, markers and removals as JSON under the mod's name and returns registry errors")
