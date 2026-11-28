-- Copy this adapter into your mod and give it your own stable publisher.mod ID.
-- Pass the GUID of the verified local character and your encoded mod state.
local owner = "exampleauthor.my-mod"
local schema = 1
local section = {}

function section.read(guid)
    if type(J4SSavesReadV1) ~= "function" then return "unavailable" end
    if type(guid) ~= "string" then return "invalid" end
    local status, revision, version, payload = J4SSavesReadV1(guid, owner, #guid, #owner)
    if status == "ok" and version > schema then return "incompatible" end
    return status, revision, version, payload
end

function section.commit(guid, expected, payload)
    if type(J4SSavesWriteV1) ~= "function" then return "unavailable" end
    if type(guid) ~= "string" or math.type(expected) ~= "integer" or
       type(payload) ~= "string" or #payload > 131072 or payload:find("\0", 1, true) then
        return "invalid"
    end
    return J4SSavesWriteV1(guid, owner, expected, schema, payload, #guid, #owner, #payload)
end

return section
