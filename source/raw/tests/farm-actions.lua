-- RuneSchemaFarm Lua wrapper: request text, results and refusals.
-- Usage: lua farm-actions.lua <path to source/raw/include/Runtime/FarmLua.h>
local header = assert(io.open(assert(arg[1], "header path required"), "rb")):read("a")
local prelude = assert(header:match('R"lua%((.-)%)lua"'), "prelude not found")

local sent, reply = {}, "ok"
function RuneSchemaFarmExchange(text) sent[#sent + 1] = text; return reply end
assert(load(prelude))()

local known = { Read = true, Water = true, Till = true, Plant = true, Compost = true, Harvest = true, Cure = true }
for name in pairs(RuneSchemaFarm) do assert(known[name], "unexpected farm call: " .. name) end

local ok, err = RuneSchemaFarm.Water(4968)
assert(ok == true and err == nil and sent[1] == "Water 4968")
assert(RuneSchemaFarm.Water(1099511627775, 1) and sent[2] == "Water 1099511627775 1")
assert(RuneSchemaFarm.Water(4968.0) and sent[3] == "Water 4968", "a whole float is a valid id")

reply = "no this plot is already watered"
ok, err = RuneSchemaFarm.Water(4968)
assert(ok == false and err == "this plot is already watered", tostring(err))
local plot, why = RuneSchemaFarm.Read(4968)
assert(plot == nil and why == "this plot is already watered" and sent[5] == "Read 4968")

reply = "ok Stage=Planted;Growth=1;Water=2;PreferredTier=true;GrowthLock=false;YieldMultiplier=1.150000;NextUpdateTicks=38988000000000"
plot = assert(RuneSchemaFarm.Read(4968))
assert(plot.Stage == "Planted" and plot.Growth == 1 and plot.Water == 2 and plot.NextUpdateTicks == 38988000000000)
assert(plot.PreferredTier == true and plot.GrowthLock == false and plot.YieldMultiplier == 1.15)

local before = #sent
for _, bad in ipairs({ 0, -1, 1.5, "x", {}, false }) do
  ok, err = RuneSchemaFarm.Water(bad)
  assert(ok == false and err:find("plot id", 1, true), tostring(err))
end
ok, err = RuneSchemaFarm.Water(nil)
assert(ok == false and err:find("plot id", 1, true))
ok, err = RuneSchemaFarm.Water(4968, "clean")
assert(ok == false and err == "that water type does not exist")
ok, err = RuneSchemaFarm.Plant(4968)
assert(ok == false and err == "that plant does not exist")
ok, err = RuneSchemaFarm.Plant(4968, "cabbage")
assert(ok == false and err == "that plant does not exist")
ok, err = RuneSchemaFarm.Compost(4968, "super")
assert(ok == false and err == "that compost level does not exist")
ok, err = RuneSchemaFarm.Till(0)
assert(ok == false and err:find("plot id", 1, true))
for _, name in ipairs({ "Harvest", "Cure" }) do
  ok, err = RuneSchemaFarm[name](1.5)
  assert(ok == false and err:find("plot id", 1, true))
end
assert(#sent == before, "bad arguments never reach the game")

reply = "ok"
assert(RuneSchemaFarm.Till(4968) == true and sent[#sent] == "Till 4968")
assert(RuneSchemaFarm.Plant(4968, 2) == true and sent[#sent] == "Plant 4968 2")
assert(RuneSchemaFarm.Compost(4968) == true and sent[#sent] == "Compost 4968")
assert(RuneSchemaFarm.Compost(4968, 2) == true and sent[#sent] == "Compost 4968 2")
assert(RuneSchemaFarm.Harvest(4968) == true and sent[#sent] == "Harvest 4968")
assert(RuneSchemaFarm.Cure(4968) == true and sent[#sent] == "Cure 4968")
reply = "no this plot is not diseased: Planted"
ok, err = RuneSchemaFarm.Cure(4968)
assert(ok == false and err == "this plot is not diseased: Planted")
reply = "no this plot is already tilled"
ok, err = RuneSchemaFarm.Till(4968)
assert(ok == false and err == "this plot is already tilled")

reply = nil
ok, err = RuneSchemaFarm.Water(4968)
assert(ok == false and err:find("unavailable", 1, true))
print("PASS: RuneSchemaFarm sends one plot per call and returns results or reasons")
