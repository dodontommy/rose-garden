-- One process of MAME's run of a whole game's list (runner/whole_game/whole_game.py): it runs frames START to LAST,
-- traces those from TRACE_FROM as tools/ibtools/trace.lua does, writes the list's pokes (the bytes for frame N at the
-- end of frame N-1, right after its line is taken, as ibara-headless --pokes writes them before frame N runs), and
-- saves the state after frame SAVE_AT if SAVE names one.
-- From power-on (LOAD "") MAME plays the recording of the inputs back (the reference clock, as tools/ibtools/oracle.py
-- runs it). From a state (LOAD names it, saved after frame START-1), the script sets the inputs itself, as
-- tools/ibtools/record.lua does: those of frame N+1 at the end of frame N. A button set from a script reaches the game
-- only through MAME's next input update, at the end of a frame, and the inputs are not in a state; so the buttons of
-- frame START are set first, one frame is run from power-on for that update, and only then is the state loaded.
-- Frames not traced are run fast: of the 8 MB the trace reads at the end of each frame, only the 8 bytes of the
-- driver's idle-loop speedup are read there, in the same order: their read handler is the only part of that read that
-- does anything (it can spin the CPU; findings.md, "The runner (milestone 1)"); the rest is plain RAM.
-- Writes one line per frame traced: F <frame> <ram crc32> <fb crc32>   (docs/spec/trace-format.md)
local m = manager.machine
local mem = m.devices[":maincpu"].spaces["program"]
local scr = m.screens[":screen"]
local zlib = require("zlib")

local START, TRACE_FROM, LAST = @START@, @TRACE_FROM@, @LAST@
local SAVE_AT, SAVE, LOAD = @SAVE_AT@, @SAVE@, @LOAD@  -- state names, "" for none
local SPEEDUP = @SPEEDUP@  -- the first of the speedup's 8 bytes of work RAM
local OUT = @OUT@
local NOW = @NOW@          -- list of {port, field, value}: every button as it is in frame START (from a state)
local EVENTS = @EVENTS@    -- frame -> list of {port, field, value}: their changes (from a state)
local POKES = @POKES@      -- frame -> list of {address, {bytes...}}, written before that frame

local function set(list)
  for _, e in ipairs(list) do m.ioport.ports[e[1]].fields[e[2]]:set_value(e[3]) end
end

local out = assert(io.open(OUT, "w"))
out:write("# ibara-trace 1\n")
local before_load = LOAD ~= ""
if before_load then set(NOW) end
local n = START - 1
emu.register_frame_done(function()
  if before_load then
    before_load = false
    m:load(LOAD)
    return
  end
  n = n + 1
  if n > LAST then
    m:exit()
    return
  end
  if n >= TRACE_FROM then
    local ram = mem:read_range(0x0c000000, 0x0c7fffff, 8)
    local bgr = scr:pixels():gsub("(...).", "%1")
    out:write(string.format("F %d %08x %08x\n", n, zlib.crc32()(ram), zlib.crc32()(bgr)))
  else
    for a = SPEEDUP, SPEEDUP + 7 do mem:read_u8(a) end
  end
  if EVENTS[n + 1] then set(EVENTS[n + 1]) end
  local list = POKES[n + 1]
  if list then
    for _, p in ipairs(list) do
      for i, b in ipairs(p[2]) do mem:write_u8(p[1] + i - 1, b) end
    end
  end
  if n == SAVE_AT and SAVE ~= "" then m:save(SAVE) end
  if n >= LAST then
    out:write("# end\n")
    out:close()
    if SAVE_AT < LAST then m:exit() end
  end
end)
