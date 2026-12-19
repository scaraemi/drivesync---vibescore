-- Tests of ScoreBridge_Sync.lua against a stand-in of REAPER's API (only what the script uses).
--   lua5.4 test_reaper_sync.lua            (from this folder)
-- The stand-in can count BPM in quarter notes or in the time signature's denominator, to check that the script
-- gets the quarter notes right either way.

local here = arg[0]:match("^(.*)[/\\]") or "."
local tmp = os.tmpname()
os.remove(tmp)
os.execute('mkdir -p "' .. tmp .. '/sync"')

local failures = 0
local function check(cond, what)
  if not cond then
    failures = failures + 1
    print("FAIL: " .. what)
  end
end
local function near(a, b) return math.abs(a - b) < 1e-6 end

local function fakeReaper(bpmUnit)
  local r = { markers = {}, ext = {}, base = 120 }
  local track = { items = {}, ext = {}, fx = {} }
  r.track = track
  track.fx[1] = { name = "VST3i: ScoreBridge (appgate.work)", guid = "{FX1}",
                  params = { { "Volume", 0.77 }, { "Sync ID", 123 / 1048576 }, { "Source", 0 }, { "Tempo to DAW", 1 } } }

  -- Tempo map: markers by time; a quarter lasts 60/bpm s, or 60/bpm * den/4 if BPM counts the denominator
  local function quarterSeconds(m)
    local s = 60 / m.bpm
    if bpmUnit == "denominator" then s = s * (m.den or 4) / 4 end
    return s
  end
  local function segments()
    local list, q, den = {}, 0, 4
    table.sort(r.markers, function(a, b) return a.time < b.time end)
    local prev = { time = 0, bpm = r.base, den = 4 }
    for _, m in ipairs(r.markers) do
      q = q + (m.time - prev.time) / quarterSeconds(prev)
      if m.num > 0 then den = m.den end
      local seg = { time = m.time, q = q, bpm = m.bpm, den = den }
      list[#list + 1] = seg
      prev = seg
    end
    if #list == 0 or list[1].time > 0 then table.insert(list, 1, { time = 0, q = 0, bpm = r.base, den = 4 }) end
    return list
  end
  function r.TimeMap2_QNToTime(_, qn)
    local segs = segments()
    local seg = segs[1]
    for _, s in ipairs(segs) do if s.q <= qn + 1e-12 then seg = s end end
    return seg.time + (qn - seg.q) * quarterSeconds(seg)
  end

  function r.GetOS() return "Other" end
  function r.CountTracks() return 1 end
  function r.GetTrack() return track end
  function r.TrackFX_GetCount(t) return #t.fx end
  function r.TrackFX_GetFXName(t, fx) return true, t.fx[fx + 1].name end
  function r.TrackFX_GetFXGUID(t, fx) return t.fx[fx + 1].guid end
  function r.TrackFX_GetNumParams(t, fx) return #t.fx[fx + 1].params end
  function r.TrackFX_GetParamName(t, fx, i) return true, t.fx[fx + 1].params[i + 1][1] end
  function r.TrackFX_GetParamNormalized(t, fx, i) return t.fx[fx + 1].params[i + 1][2] end
  function r.TrackFX_SetParamNormalized(t, fx, i, v) t.fx[fx + 1].params[i + 1][2] = v return true end
  function r.GetSetMediaTrackInfo_String(t, key, v, set)
    if set then t.ext[key] = v end
    return true, t.ext[key] or ""
  end
  function r.GetProjExtState(_, sec, key) local v = r.ext[sec .. "/" .. key] return v and 1 or 0, v or "" end
  function r.SetProjExtState(_, sec, key, v) r.ext[sec .. "/" .. key] = v end
  function r.CountTempoTimeSigMarkers() return #r.markers end
  function r.DeleteTempoTimeSigMarker(_, i) table.remove(r.markers, i + 1) return true end
  function r.SetTempoTimeSigMarker(_, idx, time, _, _, bpm, num, den)
    local m = { time = time, bpm = bpm, num = num, den = den }
    if idx < 0 then r.markers[#r.markers + 1] = m else r.markers[idx + 1] = m end
    return true
  end
  function r.UpdateTimeline() end
  function r.UpdateArrange() end
  function r.Undo_BeginBlock() end
  function r.Undo_EndBlock() end
  function r.PreventUIRefresh() end
  function r.CountTrackMediaItems(t) return #t.items end
  function r.GetTrackMediaItem(t, i) return t.items[i + 1] end
  function r.DeleteTrackMediaItem(t, item)
    for i, it in ipairs(t.items) do if it == item then table.remove(t.items, i) return true end end
  end
  function r.CreateNewMIDIItemInProj(t, a, b, qn)
    assert(qn, "positions in quarter notes")
    local item = { startQ = a, endQ = b, ext = {}, take = { notes = {}, ccs = {}, sorted = false } }
    t.items[#t.items + 1] = item
    return item
  end
  function r.GetSetMediaItemInfo_String(item, key, v, set)
    if set then item.ext[key] = v end
    return true, item.ext[key] or ""
  end
  function r.SetMediaItemInfo_Value(item, key, v) item[key] = v end
  function r.GetActiveTake(item) return item.take end
  function r.GetSetMediaItemTakeInfo_String(take, key, v, set) if set then take[key] = v end return true, take[key] end
  function r.MIDI_GetPPQPosFromProjQN(_, qn) return qn * 960 end
  function r.MIDI_InsertNote(take, _, _, a, b, ch, key, vel)
    take.notes[#take.notes + 1] = { a = a, b = b, ch = ch, key = key, vel = vel }
  end
  function r.MIDI_InsertCC(take, _, _, ppq, msg, ch, a, b)
    take.ccs[#take.ccs + 1] = { ppq = ppq, msg = msg, ch = ch, a = a, b = b }
  end
  function r.MIDI_Sort(take) take.sorted = true end
  return r
end

local function writeScore(hash)
  local f = io.open(tmp .. "/sync/123.sb", "wb")
  f:write("scorebridge 1\nid 123\nhash " .. hash .. "\nname Violino\ndivision 480\nend 9.000000\n" ..
          "tempo 0.000000 90.000\ntempo 3.000000 140.000\n" ..
          "timesig 0.000000 3 4\ntimesig 3.000000 6 8\n" ..
          "program 0.000000 2 40\ncc 0.000000 2 7 100\nbend 1.000000 2 8192\n" ..
          "note 1.000000 0.500000 2 67 80\nnote 4.500000 1.500000 2 69 90\n")
  f:close()
end

for _, unit in ipairs({ "quarter", "denominator" }) do
  reaper = fakeReaper(unit)
  SCOREBRIDGE_TEST = true
  package.loaded["ScoreBridge_Sync"] = nil
  local saved = os.getenv
  os.getenv = function(k) if k == "SCOREBRIDGE_CONFIG_DIR" then return tmp end return saved(k) end
  local M = dofile(here .. "/ScoreBridge_Sync.lua")
  writeScore("aaaa")

  local clips, tempos = M.tick()
  check(clips == 1 and tempos == 1, unit .. ": first pass writes the clip and the tempo map")
  check(#reaper.markers == 2, unit .. ": two markers")
  local m1, m2 = reaper.markers[1], reaper.markers[2]
  check(near(m1.time, 0) and m1.num == 3 and m1.den == 4, unit .. ": 3/4 at the start")
  check(m2.num == 6 and m2.den == 8, unit .. ": 6/8 at the second marker")
  check(near(m2.time, 2.0), unit .. ": three quarters at 90 BPM = 2 s (got " .. m2.time .. ")")
  -- Quarters last what the score says, in both units
  local q = reaper.TimeMap2_QNToTime(0, 5) - reaper.TimeMap2_QNToTime(0, 4)
  check(near(q, 60 / 140), unit .. ": a quarter at 140 BPM lasts 60/140 s (got " .. q .. ")")

  local item = reaper.track.items[1]
  check(#reaper.track.items == 1 and item.startQ == 0 and item.endQ == 9, unit .. ": one item, 9 quarters")
  check(item["C_BEATATTACHMODE"] == 1, unit .. ": item in beats")
  local n = item.take.notes
  check(#n == 2 and n[1].a == 960 and n[1].b == 1440 and n[1].ch == 2 and n[1].key == 67 and n[1].vel == 80,
        unit .. ": first note")
  check(n[2].a == 4.5 * 960 and n[2].b == 6 * 960, unit .. ": second note")
  local c = item.take.ccs
  check(#c == 3 and c[1].msg == 0xC0 and c[1].a == 40 and c[2].msg == 0xB0 and c[3].msg == 0xE0 and c[3].a == 0
        and c[3].b == 64, unit .. ": program, volume, pitch bend")
  check(item.take.sorted, unit .. ": sorted")
  check(reaper.track.fx[1].params[3][2] == 1, unit .. ": Source set to Track MIDI")

  local clips2, tempos2 = M.tick()
  check(clips2 == 0 and tempos2 == 0, unit .. ": nothing changed, nothing written")

  writeScore("bbbb")
  local clips3 = M.tick()
  check(clips3 == 1 and #reaper.track.items == 1, unit .. ": a new score replaces the item, does not add one")

  -- A user's own item on the track stays
  table.insert(reaper.track.items, 1, { ext = {}, take = {} })
  writeScore("cccc")
  M.tick()
  check(#reaper.track.items == 2, unit .. ": the user's item stays")

  -- Tempo to DAW off: the clip is written, the tempo map not touched
  reaper.track.fx[1].params[4][2] = 0
  reaper.markers = {}
  writeScore("dddd")
  local clips4, tempos4 = M.tick()
  check(clips4 == 1 and tempos4 == 0 and #reaper.markers == 0, unit .. ": Tempo to DAW off")
  os.getenv = saved
end

os.execute('rm -rf "' .. tmp .. '"')
print(failures == 0 and "all passed" or (failures .. " failures"))
os.exit(failures == 0 and 0 or 1)
