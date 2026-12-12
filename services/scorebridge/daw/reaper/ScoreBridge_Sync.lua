-- ScoreBridge for REAPER: keeps each ScoreBridge track's MIDI clip, and the project's tempo map and time
-- signatures, in step with the score being edited in MuseScore.
--
-- A VST3 plugin cannot put a clip on its track nor change the project's tempo: the plugin writes the score
-- (<config>/ScoreBridge/sync/<Sync ID>.sb, see services/scorebridge/plugin/source/sync.h) and this script, left
-- running in REAPER, does the rest:
--   * on the plugin's track, a MIDI item "ScoreBridge" from the start of the project with the score's notes,
--     programs and controllers, replaced at every change (an edit made to it in REAPER is replaced too:
--     the score is in MuseScore);
--   * the plugin's "Source" set to "Track MIDI", so it plays that item and not the score on its own;
--   * the project's tempo and time signature markers rewritten from the score, if the plugin's "Tempo to DAW" is
--     on (only the first such plugin, in track order, if there are more).
--
-- Install: Actions > Show action list > New action > Load ReaScript, choose this file, run it. It keeps running
-- (it is a toggle: run it again to stop). To have it always: add it to Scripts/__startup.lua or SWS's startup action.

local SYNC_EXT = "ScoreBridge"
local POLL_SECONDS = 0.5

local M = {}

-- ---- Files --------------------------------------------------------------------------------------------------

function M.configDir()
  local over = os.getenv("SCOREBRIDGE_CONFIG_DIR")
  if over and over ~= "" then return over end
  local os_name = reaper.GetOS()
  if os_name:match("^Win") then
    return (os.getenv("APPDATA") or "") .. "\\ScoreBridge"
  elseif os_name:match("^OSX") or os_name:match("^mac") then
    return (os.getenv("HOME") or "") .. "/Library/Application Support/ScoreBridge"
  end
  local base = os.getenv("XDG_CONFIG_HOME")
  if not base or base == "" then base = (os.getenv("HOME") or "") .. "/.config" end
  return base .. "/ScoreBridge"
end

local function syncPath(id)
  local sep = package.config:sub(1, 1)
  return M.configDir() .. sep .. "sync" .. sep .. tostring(id) .. ".sb"
end

local function readFile(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local text = f:read("a")
  f:close()
  return text
end

-- The score as the plugin wrote it; nil if it is not (yet) there or not complete
function M.parse(text)
  if not text or not text:match("^scorebridge 1\n") then return nil end
  local s = { tempos = {}, timesigs = {}, notes = {}, events = {}, name = "" }
  for line in text:gmatch("[^\n]+") do
    local kind, rest = line:match("^(%S+)%s?(.*)$")
    if kind == "hash" then s.hash = rest
    elseif kind == "id" then s.id = tonumber(rest)
    elseif kind == "name" then s.name = rest
    elseif kind == "end" then s.endQ = tonumber(rest)
    elseif kind == "tempo" then
      local q, bpm = rest:match("^(%S+) (%S+)$")
      s.tempos[#s.tempos + 1] = { q = tonumber(q), bpm = tonumber(bpm) }
    elseif kind == "timesig" then
      local q, n, d = rest:match("^(%S+) (%S+) (%S+)$")
      s.timesigs[#s.timesigs + 1] = { q = tonumber(q), num = tonumber(n), den = tonumber(d) }
    elseif kind == "note" then
      local q, len, ch, key, vel = rest:match("^(%S+) (%S+) (%S+) (%S+) (%S+)$")
      s.notes[#s.notes + 1] = { q = tonumber(q), len = tonumber(len), ch = tonumber(ch), key = tonumber(key), vel = tonumber(vel) }
    elseif kind == "cc" then
      local q, ch, n, v = rest:match("^(%S+) (%S+) (%S+) (%S+)$")
      s.events[#s.events + 1] = { q = tonumber(q), msg = 0xB0, ch = tonumber(ch), a = tonumber(n), b = tonumber(v) }
    elseif kind == "program" then
      local q, ch, p = rest:match("^(%S+) (%S+) (%S+)$")
      s.events[#s.events + 1] = { q = tonumber(q), msg = 0xC0, ch = tonumber(ch), a = tonumber(p), b = 0 }
    elseif kind == "bend" then
      local q, ch, v = rest:match("^(%S+) (%S+) (%S+)$")
      v = tonumber(v)
      s.events[#s.events + 1] = { q = tonumber(q), msg = 0xE0, ch = tonumber(ch), a = v % 128, b = v // 128 }
    end
  end
  if not s.hash or #s.tempos == 0 then return nil end
  return s
end

-- ---- The plugins in the project -----------------------------------------------------------------------------

local paramCache = {}   -- FX GUID -> { sync = i, source = i, tempo = i }

local function params(track, fx)
  local guid = reaper.TrackFX_GetFXGUID(track, fx)
  local p = paramCache[guid]
  if p then return p end
  p = {}
  for i = 0, reaper.TrackFX_GetNumParams(track, fx) - 1 do
    local _, name = reaper.TrackFX_GetParamName(track, fx, i, "")
    if name == "Sync ID" then p.sync = i
    elseif name == "Source" then p.source = i
    elseif name == "Tempo to DAW" then p.tempo = i end
  end
  if p.sync then paramCache[guid] = p end
  return p
end

--! Every ScoreBridge in the project, in track order: { track, fx, id, tempo (bool), params }
function M.instances()
  local list = {}
  for t = 0, reaper.CountTracks(0) - 1 do
    local track = reaper.GetTrack(0, t)
    for fx = 0, reaper.TrackFX_GetCount(track) - 1 do
      local _, name = reaper.TrackFX_GetFXName(track, fx, "")
      if name:find("ScoreBridge", 1, true) then
        local p = params(track, fx)
        if p.sync then
          local id = math.floor(reaper.TrackFX_GetParamNormalized(track, fx, p.sync) * 1048576 + 0.5)
          local tempo = not p.tempo or reaper.TrackFX_GetParamNormalized(track, fx, p.tempo) >= 0.5
          list[#list + 1] = { track = track, fx = fx, id = id, tempo = tempo, params = p }
        end
      end
    end
  end
  return list
end

-- ---- Tempo and time signatures ------------------------------------------------------------------------------

--! The score's changes, in order: { q, bpm, num, den } (num 0: the time signature does not change there)
function M.tempoMap(s)
  local at, order = {}, {}
  local function point(q)
    local key = string.format("%.6f", q)
    if not at[key] then
      at[key] = { q = q, num = 0, den = 0 }
      order[#order + 1] = at[key]
    end
    return at[key]
  end
  for _, t in ipairs(s.tempos) do point(t.q).bpm = t.bpm end
  for _, t in ipairs(s.timesigs) do
    local p = point(t.q)
    p.num, p.den = t.num, t.den
  end
  table.sort(order, function(a, b) return a.q < b.q end)
  local bpm = s.tempos[1].bpm
  for _, p in ipairs(order) do
    p.bpm = p.bpm or bpm
    bpm = p.bpm
  end
  return order
end

function M.applyTempo(s)
  for i = reaper.CountTempoTimeSigMarkers(0) - 1, 0, -1 do
    reaper.DeleteTempoTimeSigMarker(0, i)
  end
  for _, p in ipairs(M.tempoMap(s)) do
    local time = reaper.TimeMap2_QNToTime(0, p.q)
    reaper.SetTempoTimeSigMarker(0, -1, time, -1, -1, p.bpm, p.num, p.den, false)
    -- A quarter note must last 60/bpm seconds whatever unit REAPER counts its BPM in for this time signature:
    -- measure it and correct the marker if not
    local idx = reaper.CountTempoTimeSigMarkers(0) - 1
    local quarter = reaper.TimeMap2_QNToTime(0, p.q + 1) - reaper.TimeMap2_QNToTime(0, p.q)
    local want = 60 / p.bpm
    if quarter > 0 and math.abs(quarter - want) > 1e-6 then
      reaper.SetTempoTimeSigMarker(0, idx, time, -1, -1, p.bpm * quarter / want, p.num, p.den, false)
    end
  end
  reaper.UpdateTimeline()
end

-- ---- The clip ------------------------------------------------------------------------------------------------

local function isOurs(item)
  local _, tag = reaper.GetSetMediaItemInfo_String(item, "P_EXT:" .. SYNC_EXT, "", false)
  return tag ~= nil and tag ~= ""
end

function M.applyClip(inst, s)
  local track = inst.track
  for i = reaper.CountTrackMediaItems(track) - 1, 0, -1 do
    local item = reaper.GetTrackMediaItem(track, i)
    if isOurs(item) then reaper.DeleteTrackMediaItem(track, item) end
  end
  local endQ = math.max(s.endQ or 0, 1)
  local item = reaper.CreateNewMIDIItemInProj(track, 0, endQ, true)
  if not item then return false end
  reaper.GetSetMediaItemInfo_String(item, "P_EXT:" .. SYNC_EXT, tostring(inst.id), true)
  reaper.SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 1)   -- in beats: it follows the tempo map
  local take = reaper.GetActiveTake(item)
  reaper.GetSetMediaItemTakeInfo_String(take, "P_NAME", "ScoreBridge" .. (s.name ~= "" and (": " .. s.name) or ""), true)
  for _, e in ipairs(s.events) do
    reaper.MIDI_InsertCC(take, false, false, reaper.MIDI_GetPPQPosFromProjQN(take, e.q), e.msg, e.ch, e.a, e.b)
  end
  for _, n in ipairs(s.notes) do
    local a = reaper.MIDI_GetPPQPosFromProjQN(take, n.q)
    local b = reaper.MIDI_GetPPQPosFromProjQN(take, n.q + n.len)
    reaper.MIDI_InsertNote(take, false, false, a, b, n.ch, n.key, n.vel, true)
  end
  reaper.MIDI_Sort(take)
  -- The plugin plays this item now, not the score on its own
  if inst.params.source then
    reaper.TrackFX_SetParamNormalized(track, inst.fx, inst.params.source, 1)
  end
  return true
end

-- ---- The loop --------------------------------------------------------------------------------------------------

local function trackHash(track, id, value)
  local key = "P_EXT:" .. SYNC_EXT .. "_" .. tostring(id)
  if value then
    reaper.GetSetMediaTrackInfo_String(track, key, value, true)
  else
    local _, v = reaper.GetSetMediaTrackInfo_String(track, key, "", false)
    return v
  end
end

--! One pass: applies what changed. Returns how many clips and tempo maps it wrote.
function M.tick()
  local clips, tempos = 0, 0
  local tempoDone = false
  local _, appliedTempo = reaper.GetProjExtState(0, SYNC_EXT, "tempo")
  for _, inst in ipairs(M.instances()) do
    local s = M.parse(readFile(syncPath(inst.id)))
    if s then
      local clipChanged = trackHash(inst.track, inst.id) ~= s.hash
      local tempoChanged = inst.tempo and not tempoDone and appliedTempo ~= (tostring(inst.id) .. ":" .. s.hash)
      if clipChanged or tempoChanged then
        reaper.Undo_BeginBlock()
        reaper.PreventUIRefresh(1)
        if tempoChanged then
          M.applyTempo(s)   -- first: the clip is placed on the new map
          reaper.SetProjExtState(0, SYNC_EXT, "tempo", tostring(inst.id) .. ":" .. s.hash)
          tempos = tempos + 1
        end
        if clipChanged or tempoChanged then
          if M.applyClip(inst, s) then
            trackHash(inst.track, inst.id, s.hash)
            clips = clips + 1
          end
        end
        reaper.PreventUIRefresh(-1)
        reaper.UpdateArrange()
        reaper.Undo_EndBlock("ScoreBridge: score from MuseScore", -1)
      end
      if inst.tempo then tempoDone = true end
    end
  end
  return clips, tempos
end

if SCOREBRIDGE_TEST then return M end

-- Run as a toggle action
local _, _, section, command = reaper.get_action_context()
reaper.SetToggleCommandState(section, command, 1)
reaper.RefreshToolbar2(section, command)
reaper.atexit(function()
  reaper.SetToggleCommandState(section, command, 0)
  reaper.RefreshToolbar2(section, command)
end)

local last = 0
local function loop()
  local now = reaper.time_precise()
  if now - last >= POLL_SECONDS then
    last = now
    local ok, err = pcall(M.tick)
    if not ok then reaper.ShowConsoleMsg("ScoreBridge: " .. tostring(err) .. "\n") end
  end
  reaper.defer(loop)
end
loop()
