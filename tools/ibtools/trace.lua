-- Pass 2 of the reference, run inside MAME by `ibara` while it plays the recording back.
-- Gate machinery: locked, changed only by a person.
-- Writes one line per video frame: F <frame> <ram crc32> <fb crc32>   (docs/spec/trace-format.md)
local m = manager.machine
local mem = m.devices[":maincpu"].spaces["program"]
local scr = m.screens[":screen"]
local zlib = require("zlib")

local FRAMES = @FRAMES@
local OUT = @OUT@
local SNAPS = @SNAPS@   -- frame -> png path

local out = assert(io.open(OUT, "w"))
out:write("# ibara-trace 1\n")
local n = 0
emu.register_frame_done(function()
  n = n + 1
  local ram = mem:read_range(0x0c000000, 0x0c7fffff, 8)
  local bgr = scr:pixels():gsub("(...).", "%1")
  out:write(string.format("F %d %08x %08x\n", n, zlib.crc32()(ram), zlib.crc32()(bgr)))
  if SNAPS[n] then scr:snapshot(SNAPS[n]) end
  if n >= FRAMES then
    out:write("# end\n")
    out:close()
    m:exit()
  end
end)
