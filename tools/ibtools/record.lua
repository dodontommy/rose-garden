-- Pass 1 of the reference, run inside MAME by `ibara`: plays the scenario's inputs while MAME records them.
-- Gate machinery: locked, changed only by a person.
local m = manager.machine
local FRAMES = @FRAMES@
local EVENTS = @EVENTS@ -- frame -> list of {port, field, value}

local function apply(frame)
  local list = EVENTS[frame]
  if not list then return end
  for _, e in ipairs(list) do
    m.ioport.ports[e[1]].fields[e[2]]:set_value(e[3])
  end
end

-- Inputs listed for frame N are in place while frame N is emulated.
apply(1)
local n = 0
emu.register_frame_done(function()
  n = n + 1
  if n >= FRAMES + 2 then m:exit() else apply(n + 1) end
end)
