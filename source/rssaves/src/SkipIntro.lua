-- J4SSaves: skip the opening cinematic on new characters (setting SkipNewCharacterIntro, on by default).
-- The intro video plays only the first time a character enters a world, so existing characters never see
-- it. J4SSaves finishes it through the game's own path and writes nothing to the save.
local M = {}
-- The game's own switch for the intro (its default config sets it to 0). When it takes, the game skips the
-- intro itself; the widget routes below only run if the intro still appears.
M.Variable = "Dom.SkipNarrativeIntro"
M.SystemLibrary = "/Script/Engine.Default__KismetSystemLibrary"
M.ControllerClass = "/Script/Dominion.DominionPlayerController"
M.WidgetClass = "/Script/Dominion.NarrativeIntroWidget"
M.MediaPlayerClass = "/Script/MediaAssets.MediaPlayer"
-- The widget's own skip or finish function, once confirmed in the running game, for example
-- "/Script/Dominion.NarrativeIntroWidget:SkipIntro". Until then the video is played to its end.
M.SkipFunctions = {}

local last
local function report(message)
    if message ~= last then print("[RSSaves] Opening cinematic: " .. message); last = message end
end

-- settings.json text, or nil when there is none. Missing or anything but false means on.
function M.Enabled(text)
    if type(text) ~= "string" then return true end
    return text:match('"SkipNewCharacterIntro"%s*:%s*(%a+)') ~= "false"
end

local function settingsPath(source)
    local folder = (source or ""):match("^@(.*)[/\\]scripts[/\\][^/\\]+$")
    return folder and (folder .. "/settings.json") or nil
end
M.SettingsPath = settingsPath

local function readSettings()
    -- RSSaves: the value comes from RuneSchema's settings.ini [rssaves], in settings.json form.
    if type(RSSavesSettingsJson) == "function" then
        local ok, text = pcall(RSSavesSettingsJson)
        if ok and type(text) == "string" then return text end
    end
    local path = settingsPath(debug.getinfo(1, "S").source)
    if not path then return nil end
    local file = io.open(path, "rb")
    if not file then return nil end
    local text = file:read("a")
    file:close()
    return text
end

function M.RestorePlayerControl()
    pcall(function()
        local controller = FindFirstOf("DominionPlayerController")
        if not controller or not controller:IsValid() then return end
        pcall(function() controller:SetCinematicMode(false, false, false, true, true) end)
        pcall(function() controller:ResetIgnoreInputFlags() end)
        pcall(function() controller:ResetIgnoreMoveInput() end)
        pcall(function() controller:ResetIgnoreLookInput() end)
        pcall(function() controller.bShowMouseCursor = false end)
        pcall(function() controller:FlushPressedKeys() end)
        local wbl = StaticFindObject("/Script/UMG.Default__WidgetBlueprintLibrary")
        if wbl and wbl:IsValid() then
            pcall(function() wbl:SetInputMode_GameOnly(controller, false) end)
            pcall(function() wbl:SetFocusToGameViewport() end)
        end
        local pawn = controller.Pawn
        if pawn and pawn:IsValid() then
            pcall(function() pawn:EnableInput(controller) end)
        end
    end)
end

function M.Skip(widget)
    for _, path in ipairs(M.SkipFunctions) do
        local fn = StaticFindObject(path)
        local name = path:match(":([%w_]+)$")
        if name and fn and fn:IsValid() and pcall(function() widget[name](widget) end) then
            report("skipped (" .. name .. ")")
            M.RestorePlayerControl()
            return true
        end
    end
    -- Play the video to its end, so the game's normal end-of-video path finishes the intro.
    local ok, done = pcall(function()
        local player = widget.VideoPlayer
        local class = StaticFindObject(M.MediaPlayerClass)
        if not player or not player:IsValid() or not class or not class:IsValid() or not player:IsA(class) then return false end
        local duration = player:GetDuration()
        if duration == nil then return false end
        -- Guard against zero-duration before MediaPlayer opens the source.
        local ticks = type(duration) == "table" and duration.Ticks or duration
        if type(ticks) == "number" and ticks <= 0 then return false end
        return player:Seek(duration) == true
    end)
    if ok and done then
        report("skipped (video played to its end)")
        M.RestorePlayerControl()
        return true
    end
    report("could not be skipped automatically; press the skip key twice to skip it")
    return false
end

-- Sets the game's own switch to match the setting and reports whether the game took it.
local switched = false
function M.SetNative(context, on)
    if not on and not switched then return false end
    local ok, value = pcall(function()
        local library = StaticFindObject(M.SystemLibrary)
        if not library or not library:IsValid() then return nil end
        library:ExecuteConsoleCommand(context, M.Variable .. (on and " 1" or " 0"), nil)
        return library:GetConsoleVariableIntValue(M.Variable)
    end)
    local took = ok and value == (on and 1 or 0)
    if on then
        switched = took
        report(took and "skipped by the game's own setting" or "the game's own setting is unavailable; skipping the video instead")
    elseif took then
        switched = false
        report("off in settings")
    end
    return took
end

function M.Install()
    if not M.Enabled(readSettings()) then report("off in settings"); return false end
    -- Eagerly apply Dom.SkipNarrativeIntro=1 if a menu controller or world is already live.
    pcall(function()
        local ctx = FindFirstOf("DominionPlayerControllerMenu")
        if not ctx or not ctx:IsValid() then ctx = FindFirstOf("World") end
        if ctx and ctx:IsValid() then M.SetNative(ctx, true) end
    end)
    -- Each world's player controller: apply the setting before the intro can start.
    pcall(NotifyOnNewObject, M.ControllerClass, function(controller)
        ExecuteInGameThread(function()
            if controller and controller:IsValid() then M.SetNative(controller, M.Enabled(readSettings())) end
        end)
    end)
    local ok, problem = pcall(NotifyOnNewObject, M.WidgetClass, function(widget)
        -- Give the widget a moment to start its video, then finish it. If MediaPlayer duration is still 0,
        -- retry on a bounded schedule until the stream opens, then restore player control.
        local attempts = 0
        local function trySkip()
            if not widget or not widget:IsValid() or not M.Enabled(readSettings()) then return end
            attempts = attempts + 1
            if M.Skip(widget) then return end
            if attempts < 12 then
                ExecuteWithDelay(150, function() ExecuteInGameThread(trySkip) end)
            else
                pcall(function()
                    if widget:IsInViewport() then widget:RemoveFromParent() end
                end)
                M.RestorePlayerControl()
            end
        end
        ExecuteWithDelay(250, function() ExecuteInGameThread(trySkip) end)
    end)
    if not ok then report("unavailable: " .. tostring(problem)); return false end
    return true
end

return M
