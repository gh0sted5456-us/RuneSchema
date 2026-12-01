#pragma once
#include "Runtime/MapRegistry.h"
#include "LuaMadeSimple/LuaMadeSimple.hpp"
#include <string>

// Gives every UE4SS Lua mod a RuneSchemaMap table:
//   local ok, err = RuneSchemaMap.RegisterArea{Id="Isle", Title="Sky Isle", Min={X1,Y1}, Max={X2,Y2}, Image="MyMod/map/isle.png"}
//   RuneSchemaMap.RegisterMarker{Id="Shrine", Label="Shrine", Location={X,Y,Z}}
//   RuneSchemaMap.RemoveArea("Isle"), RuneSchemaMap.RemoveMarker("Shrine"), RuneSchemaMap.Clear()
// Each mod's registrations are recorded under its own folder name.
namespace PS::MapRegistryLua {
inline constexpr const char* Prelude=R"lua(
local owner = ...
local function encode(value, depth)
  depth = depth or 0
  if depth > 16 then error("map data is nested too deeply") end
  local kind = type(value)
  if kind == "string" then
    return '"' .. (value:gsub('[%c"\\]', function(c) return string.format("\\u%04x", c:byte()) end)) .. '"'
  elseif kind == "number" then
    if value ~= value or value == math.huge or value == -math.huge then error("map numbers must be finite") end
    return string.format("%.17g", value)
  elseif kind == "boolean" then
    return tostring(value)
  elseif kind == "table" then
    local out = {}
    if #value > 0 or next(value) == nil then
      for i = 1, #value do out[i] = encode(value[i], depth + 1) end
      return "[" .. table.concat(out, ",") .. "]"
    end
    for key, item in pairs(value) do out[#out + 1] = encode(tostring(key), depth + 1) .. ":" .. encode(item, depth + 1) end
    return "{" .. table.concat(out, ",") .. "}"
  end
  error("map data cannot contain a " .. kind)
end
local function call(op, body)
  local built, text = pcall(function()
    return '{"Op":' .. encode(op) .. ',"Owner":' .. encode(owner) .. ',"Body":' .. encode(body == nil and {} or body) .. '}'
  end)
  if not built then return false, tostring(text) end
  local reply = RuneSchemaMapExchange(text)
  if type(reply) ~= "string" then return false, "RuneSchema's map registry is unavailable" end
  if reply:find('"Accepted":true', 1, true) then return true end
  return false, reply:match('"Error":"(.-)"') or reply
end
RuneSchemaMap = {
  RegisterArea = function(area) return call("RegisterArea", area) end,
  RegisterMarker = function(marker) return call("RegisterMarker", marker) end,
  RegisterMarkers = function(markers) return call("RegisterMarkers", markers) end,
  RemoveArea = function(id) return call("RemoveArea", id) end,
  RemoveMarker = function(id) return call("RemoveMarker", id) end,
  Clear = function() return call("Clear") end,
  Read = function()
    local reply = RuneSchemaMapExchange('{"Op":"Read","Owner":' .. encode(owner) .. ',"Body":{}}')
    if type(reply) ~= "string" then return nil, "RuneSchema's map registry is unavailable" end
    return reply
  end,
  FindRegion = function(query, world)
    local body = { Query = query }
    if world ~= nil then body.World = world end
    local built, text = pcall(function()
      return '{"Op":"FindRegion","Owner":' .. encode(owner) .. ',"Body":' .. encode(body) .. '}'
    end)
    if not built then return nil, tostring(text) end
    local reply = RuneSchemaMapExchange(text)
    if type(reply) ~= "string" then return nil, "RuneSchema's map registry is unavailable" end
    return reply
  end,
  RegionAt = function(x, y, world)
    local body = { X = x, Y = y }
    if world ~= nil then body.World = world end
    local built, text = pcall(function()
      return '{"Op":"RegionAt","Owner":' .. encode(owner) .. ',"Body":' .. encode(body) .. '}'
    end)
    if not built then return nil, tostring(text) end
    local reply = RuneSchemaMapExchange(text)
    if type(reply) ~= "string" then return nil, "RuneSchema's map registry is unavailable" end
    return reply
  end,
}
)lua";

inline int Exchange(const RC::LuaMadeSimple::Lua& lua){
    std::string reply;
    try{
        if(!lua.is_string())throw std::runtime_error("RuneSchemaMapExchange expects JSON text");
        const auto text=lua.get_string();
        if(text.size()>1024*1024)throw std::runtime_error("Map registration is larger than 1 MiB");
        const auto request=nlohmann::json::parse(text,[](int depth,nlohmann::json::parse_event_t,nlohmann::json&){if(depth>24)throw std::runtime_error("Map registration is nested too deeply");return true;});
        reply=MapRegistry::Exchange(request).dump(-1,' ',false,nlohmann::json::error_handler_t::replace);
    }catch(const std::exception& error){reply=nlohmann::json{{"Accepted",false},{"Error",error.what()}}.dump(-1,' ',false,nlohmann::json::error_handler_t::replace);}
    lua.set_string(reply);return 1;
}

// Owner names are validated, so quoting them into a Lua string literal is safe.
inline void Install(const std::string& owner,RC::LuaMadeSimple::Lua& lua){
    if(!MapAreas::Owner(owner))return;
    lua.register_function("RuneSchemaMapExchange",Exchange);
    lua.execute_string(std::string("(function(...) ")+Prelude+" end)(\""+owner+"\")");
}
}
