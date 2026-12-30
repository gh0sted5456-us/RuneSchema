#pragma once
#include "Runtime/BuildingPolicy/Farming.h"
#include "Utility/Logging.h"
#include "LuaMadeSimple/LuaMadeSimple.hpp"
#include <string>

// Gives every UE4SS Lua mod a RuneSchemaFarm table. Host only, game thread only, one plot per call:
//   local ok, err = RuneSchemaFarm.Water(plotId)          -- plotId = FarmSlotComponent:GetPlotID()
//   local plot, err = RuneSchemaFarm.Read(plotId)         -- plot.Stage, plot.Water, plot.Compost, ...
//   local ok, err = RuneSchemaFarm.Till(plotId)           -- one finished dig on weeds or a dead plant
//   local ok, err = RuneSchemaFarm.Plant(plotId, plantNetId)
//   local ok, err = RuneSchemaFarm.Compost(plotId)        -- optional second value: the compost level
//   local ok, err = RuneSchemaFarm.Harvest(plotId)        -- the crop drops on the plot
//   local ok, err = RuneSchemaFarm.Cure(plotId)           -- takes no Plant Cure: charge one yourself
// These calls take nothing from anyone and give no XP: the calling mod charges for them.
namespace PS::FarmLua {
inline constexpr const char* Prelude=R"lua(
local function call(op, plot, value, missing)
  local id = math.tointeger(plot)
  if not id or id <= 0 then return false, "the plot id must be a whole number above 0" end
  local text = string.format("%s %d", op, id)
  if value ~= nil then
    local index = math.tointeger(value)
    if not index then return false, missing end
    text = string.format("%s %d", text, index)
  end
  local reply = RuneSchemaFarmExchange(text)
  if type(reply) ~= "string" then return false, "RuneSchema's farm calls are unavailable" end
  if reply:sub(1, 2) == "ok" then return true, reply:sub(4) end
  return false, reply:sub(4)
end
local function act(op, plot, value, missing)
  local ok, err = call(op, plot, value, missing)
  if ok then return true end
  return false, err
end
RuneSchemaFarm = {
  Water = function(plot, water) return act("Water", plot, water, "that water type does not exist") end,
  Till = function(plot) return act("Till", plot) end,
  Harvest = function(plot) return act("Harvest", plot) end,
  Cure = function(plot) return act("Cure", plot) end,
  Plant = function(plot, plant)
    if plant == nil then return false, "that plant does not exist" end
    return act("Plant", plot, plant, "that plant does not exist")
  end,
  Compost = function(plot, level) return act("Compost", plot, level, "that compost level does not exist") end,
  Read = function(plot)
    local ok, data = call("Read", plot)
    if not ok then return nil, data end
    local out = {}
    for key, value in data:gmatch("(%w+)=([^;]*)") do
      if value == "true" or value == "false" then out[key] = value == "true"
      else out[key] = tonumber(value) or value end
    end
    return out
  end,
}
)lua";

inline int Exchange(const RC::LuaMadeSimple::Lua& lua){
    static Buildings::AdapterState states[Buildings::FarmActions::OpCount]; // One per call, so a mismatch turns off that call only.
    std::string reply;
    try{
        // The game thread owns the plots and the states above.
        if(!RC::Unreal::IsGameThreadInitialized()||!RC::Unreal::IsInGameThread())throw Buildings::FarmActions::Refused("farm calls must run on the game thread");
        if(!lua.is_string())throw Buildings::FarmActions::Refused("unknown farm request");
        const auto request=Buildings::FarmActions::Parse(lua.get_string());
        reply=Buildings::FarmActions::Answer(states[static_cast<size_t>(request.op)],[&]{return Buildings::Farming::Act(request);},[](const char* error){
            PS::Log<LogLevel::Warning>(STR("[RS-WLD-001] [BUILDING-POLICY] FARM_ACTION_UNAVAILABLE {}; this Lua farm call is off until the game restarts. Native farming continues.\n"),PS::ToWideSafe(error));
        });
    }catch(const std::exception& error){reply=std::string("no ")+error.what();}
    catch(...){reply="no farm call failed";}
    lua.set_string(reply);return 1;
}
inline void Install(RC::LuaMadeSimple::Lua& lua){
    lua.register_function("RuneSchemaFarmExchange",Exchange);
    lua.execute_string(Prelude);
}
}
