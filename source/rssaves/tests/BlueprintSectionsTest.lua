local callback, result
local guid = "0123456789abcdef0123456789abcdef"
local owner = "demo.blueprint"
local state, revision = "", 0
local event = "J4SSaves_SectionRequestV1"
local legacyCalls = 0
local function legacy() legacyCalls = legacyCalls + 1 end
local function parameter(value)
    return {get = function() return value end}
end
local function stringParameter(value)
    return parameter({ToString = function() return value end})
end
local receiver = {
    IsValid = function() return true end,
    J4SSaves_SectionResultV1 = setmetatable({IsValid = function() return true end},
        {__call = function(_, _, ...) result = table.pack(...) end})
}
RegisterCustomEvent = function(name, handler)
    assert(name == event)
    if not callback then callback = handler end
end
UnregisterCustomEvent = function(name)
    assert(name == event)
    callback = nil
end
J4SSavesReadV1 = function(character, mod, characterSize, modSize)
    assert(character == guid and mod == owner and characterSize == #guid and modSize == #owner)
    if revision == 0 then return "missing", 0, 0, "" end
    return "ok", revision, 2, state
end
J4SSavesWriteV1 = function(character, mod, expected, schema, payload, characterSize, modSize, payloadSize)
    assert(character == guid and mod == owner and characterSize == #guid and modSize == #owner)
    assert(schema == 2 and payloadSize == #payload)
    if expected ~= revision then return "conflict", 0 end
    state, revision = payload, revision + 1
    return "ok", revision
end

RegisterCustomEvent(event, legacy)
assert(loadfile(arg[1], "t", _ENV))()
RegisterCustomEvent(event, legacy)
local function dispatch(operation, id, expected, payload)
    callback(parameter(receiver), stringParameter(operation), parameter(id), stringParameter(guid),
             stringParameter(owner), parameter(expected), parameter(2), stringParameter(payload))
end
local function request(operation, id, expected, payload)
    result = nil
    dispatch(operation, id, expected, payload)
    assert(result[1] == id)
end
request("read", 1, 0, "")
assert(result[2] == "missing" and result[3] == 0)
request("write", 2, 0, "blueprint")
assert(result[2] == "ok" and result[3] == 1 and result[4] == 2)
request("write", 3, 0, "stale")
assert(result[2] == "conflict" and revision == 1 and state == "blueprint")
request("read", 4, 0, "")
assert(result[2] == "ok" and result[3] == 1 and result[4] == 2 and result[5] == "blueprint")
state = "binary\0data"
request("read", 5, 0, "")
assert(result[2] == "invalid")
J4SSavesReadV1 = false
request("read", 6, 0, "")
assert(result[2] == "unavailable")
-- 1.2.1: delete, list and save receipts through the same events.
local deleted, receipts = nil, {}
J4SSavesDeleteV1 = function(character, mod, expected, characterSize, modSize)
    assert(character == guid and mod == owner and characterSize == #guid and modSize == #owner)
    if expected ~= 0 and expected ~= revision then return "conflict" end
    deleted = expected; return "ok"
end
J4SSavesListV1 = function(character, characterSize)
    assert(character == guid and characterSize == #guid)
    return "ok", '[{"owner":"demo.blueprint","revision":1,"schema":2,"size":9}]'
end
J4SSavesEmbeddedRevisionV1 = function(character, mod, characterSize, modSize)
    assert(character == guid and mod == owner and characterSize == #guid and modSize == #owner)
    return table.unpack(receipts)
end
request("delete", 7, 5, "")
assert(result[2] == "conflict" and deleted == nil)
request("delete", 8, 1, "")
assert(result[2] == "ok" and deleted == 1 and result[3] == 0 and result[5] == "")
request("list", 9, 0, "")
assert(result[2] == "ok" and result[5]:find('"owner":"demo.blueprint"', 1, true))
receipts = {"missing", 0, 0}
request("receipt", 10, 0, "")
assert(result[2] == "missing" and result[3] == 0 and result[5] == '{"SaveGeneration":0}')
receipts = {"ok", 3, 42}
request("receipt", 11, 0, "")
assert(result[2] == "ok" and result[3] == 3 and result[4] == 0 and result[5] == '{"SaveGeneration":42}')
J4SSavesEmbeddedRevisionV1, J4SSavesListV1, J4SSavesDeleteV1 = false, false, false
for id, operation in ipairs({"delete", "list", "receipt"}) do
    request(operation, 20 + id, 0, "")
    assert(result[2] == "unavailable")
end
request("rename", 30, 0, "")
assert(result[2] == "invalid")
assert(legacyCalls == 0)
print("Verified Blueprint read, write, conflict, delete, list, receipt, legacy handoff, text validation and unavailable results.")
