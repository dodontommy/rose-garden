-- Instruction trace of the reference, for finding where a run first differs. Run inside MAME by `ibara cputrace`
-- while it plays the scenario's recording back, with the debugger on. Gate machinery: locked.
-- One line per executed instruction: PC R0..R15 PR SR GBR VBR MACH MACL | disassembly
local m = manager.machine
local dbg = m.debugger
local FIRST, LAST, OUT = @FIRST@, @LAST@, @OUT@
local fmt = string.rep("%08X ", 23)
local regs = "pc,r0,r1,r2,r3,r4,r5,r6,r7,r8,r9,r10,r11,r12,r13,r14,r15,pr,sr,gbr,vbr,mach,macl"
local function start() dbg:command('trace ' .. OUT .. ',maincpu,noloop,{tracelog "' .. fmt .. '| ",' .. regs .. '}') end
if FIRST == 1 then start() end
dbg.execution_state = "run"
local n = 0
emu.register_frame_done(function()
  n = n + 1
  if n + 1 == FIRST then start() end
  if n >= LAST then dbg:command("trace off"); m:exit() end
end)
