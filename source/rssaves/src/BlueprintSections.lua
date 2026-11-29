-- Shared bridge for local events authored into cooked Blueprint mods.
local function value(param)
    if type(param) == "string" or type(param) == "number" then return param end
    return param:get()
end

local function text(param)
    local result = value(param)
    return type(result) == "string" and result or result:ToString()
end

local requestEvent = "J4SSaves_SectionRequestV1"
-- UE4SS reserves one callback per event name. Replace the standalone bridge on upgrade.
UnregisterCustomEvent(requestEvent)
RegisterCustomEvent(requestEvent, function(context, operationParam, requestParam,
                                                            guidParam, ownerParam, revisionParam, schemaParam, payloadParam)
    local ok, problem = pcall(function()
        local actor = context:get()
        if not actor:IsValid() then return end
        local respond = actor.J4SSaves_SectionResultV1
        if not respond or not respond:IsValid() then return end
        local request = value(requestParam)
        local operation = text(operationParam)
        local guid, owner = text(guidParam), text(ownerParam)
        if operation == "read" and type(J4SSavesReadV1) == "function" then
            local status, revision, schema, payload = J4SSavesReadV1(guid, owner, #guid, #owner)
            if payload:find("\0", 1, true) or not utf8.len(payload) then
                actor:J4SSaves_SectionResultV1(request, "invalid", 0, 0, "")
                return
            end
            actor:J4SSaves_SectionResultV1(request, status, revision, schema, payload)
        elseif operation == "write" and type(J4SSavesWriteV1) == "function" then
            local expected, schema, payload = value(revisionParam), value(schemaParam), text(payloadParam)
            local status, revision = J4SSavesWriteV1(guid, owner, expected, schema, payload, #guid, #owner, #payload)
            actor:J4SSaves_SectionResultV1(request, status, revision, status == "ok" and schema or 0, "")
        elseif operation == "delete" and type(J4SSavesDeleteV1) == "function" then
            -- Expected Revision: the newest revision being removed, or 0 for the stored one.
            local status = J4SSavesDeleteV1(guid, owner, value(revisionParam), #guid, #owner)
            actor:J4SSaves_SectionResultV1(request, status, 0, 0, "")
        elseif operation == "list" and type(J4SSavesListV1) == "function" then
            -- Owner is ignored. Payload: JSON array of owner, revision, schema and size.
            local status, list = J4SSavesListV1(guid, #guid)
            actor:J4SSaves_SectionResultV1(request, status, 0, 0, status == "ok" and list or "[]")
        elseif operation == "receipt" and type(J4SSavesEmbeddedRevisionV1) == "function" then
            -- Revision: the revision the latest acknowledged save embedded. Payload: {"SaveGeneration":n}.
            local status, embedded, generation = J4SSavesEmbeddedRevisionV1(guid, owner, #guid, #owner)
            actor:J4SSaves_SectionResultV1(request, status, math.tointeger(embedded) or 0, 0,
                string.format('{"SaveGeneration":%d}', math.tointeger(generation) or 0))
        else
            local known = {read = true, write = true, delete = true, list = true, receipt = true}
            actor:J4SSaves_SectionResultV1(request, known[operation] and "unavailable" or "invalid", 0, 0, "")
        end
    end)
    if not ok then print("[J4SSaves] Blueprint section request failed: " .. tostring(problem)) end
end)
