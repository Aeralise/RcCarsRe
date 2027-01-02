-- Simple keyboard-driven CarProfiles / GhostRecords recorder.
-- F5 starts a fresh take; F6 stops it and writes one .dat file per participant.
local message = "F5: start recording   F6: stop + save"
local messageTime = 0
local lastSaved = 0
local takeTimestamp = nil

local function setMessage(s)
  message = s
  messageTime = 4.0
end

function onFrame(dt)
  local race = rc.race()
  if not race or race.state == "menu" then
    return
  end

  if rc.input.pressed("F5") then
    if rc.recording.start() then
      takeTimestamp = os.date("%Y-%m-%d_%H-%M-%S")
      setMessage("Recording started")
    else
      setMessage("Could not start recording (start a race first)")
    end
  end

  if rc.input.pressed("F6") then
    local prefix = "take_" .. (takeTimestamp or os.date("%Y-%m-%d_%H-%M-%S"))
    local result = rc.recording.save(prefix)
    lastSaved = result.saved or 0
    takeTimestamp = nil
    setMessage("Saved " .. tostring(lastSaved) .. " profile(s): " .. prefix)
  end

  local status = rc.recording.status()
  local stateText
  if status.active then
    stateText = string.format("REC  %.1f s   cars %d   frames %d", status.seconds, status.cars, status.frames)
  else
    stateText = string.format("REC OFF   cars %d   frames %d", status.cars, status.frames)
  end
  if status.full then
    stateText = stateText .. "   INCOMPLETE"
  end

  rc.hudRect(8, 8, 300, 58, 0xb0000000)
  rc.hudText(18, 15, stateText, status.active and 0xffff6060 or 0xffffffff, 0.72, "left")
  rc.hudText(18, 39, "F5 start / reset take     F6 stop + save", 0xffdddddd, 0.55, "left")

  if messageTime > 0 then
    messageTime = messageTime - dt
    rc.hudText(400, 82, message, 0xffffff80, 0.65, "center")
  end
end
