-- Offline test of the hook's arresting wire section (tools/hook_test.cpp runs it in DCS's lua.dll):
-- the wire caught from the carrier's wire animation (a pass on deck, a trap that just ended), the published LED
-- lines, the estimate from where a trap stops without those readings (lit until it has taxied out and retracted),
-- and nothing for a carrier that is not Nimitz-class.
-- section-from: -- ---- Arresting wires
-- section-to: local function wireLines(lines)

local logs = {}
local wiresReply = 'none'
local watched
diag = {
    log = function(s) logs[#logs + 1] = s; print('  log: ' .. s) end,
    wires = function(a, b) if a == 'watch' then watched = b return end return wiresReply end,
}
local state = { sel = { type = 'CVN_71' }, feed = { trackIds = {} }, passes = { cur = {}, ended = {} } }
local PASS_RESULT = { trap = 1, bolter = 2, waveoff = 3, other = 4, none = 5 }

--@SECTION

local fail = 0
local function check(ok, what) print((ok and 'PASS ' or 'FAIL ') .. what); if not ok then fail = fail + 1 end end
local function lines() local l = {}; wireLines(l); return table.concat(l, ' ') end

-- 1. gear: wire 3 caught while pass 1 is on deck
local P = state.passes
local c1 = { id = 1, key = 'a', touched = true, touchAt = 10 }
P.cur.a = c1
wiresReply = '0 5 0 0 0 0 Nimitz_CVN_71'
wiresTick(10.1, { trkMap = {} })
check(watched == 'CVN_71', 'watch set to the chosen carrier')
check(state.wires.gear and state.wires.mask == 0, 'gear readings, none out')
wiresReply = '4 5 0 0 1 0 Nimitz_CVN_71'
wiresTick(11, { trkMap = {} })
check(c1.wireDet == 3 and c1.wire == '3', 'gear: pass 1 caught wire 3')
check(lines() == 'wires_valid=1 wires_lit=4', 'gear: published ' .. lines())
wiresReply = '0 5 0 0 0 0 Nimitz_CVN_71'
wiresTick(20, { trkMap = {} })
check(lines() == 'wires_valid=1 wires_lit=0', 'gear: retracted ' .. lines())
P.cur.a = nil

-- 2. gear: a pass that already ended in a trap 2 s ago
local c2 = { id = 2, key = 'b', result = PASS_RESULT.trap, tEnd = 29 }
P.ended = { c2 }
wiresReply = '1 5 -1 0 0 0 Nimitz_CVN_71'
wiresTick(31, { trkMap = {} })
check(c2.wireDet == 1, 'gear: an ended trap gets wire 1')
wiresReply = '0 5 0 0 0 0 Nimitz_CVN_71'
wiresTick(32, { trkMap = {} })


-- 3. no gear readings: estimate from where it stops
wiresReply = 'none'
wiresTick(35, { trkMap = {} })
check(state.wires.gear == true, 'gear still trusted for 5 s')
wiresTick(46, { trkMap = {} })
check(state.wires.gear == false, 'then the estimate')
check(lines() == 'wires_valid=2 wires_lit=0', 'estimate: published ' .. lines())
local c3 = { id = 3, key = 'c', wire = '' }
state.feed.trackIds.c = true
check(wirePendingAdd(50, c3) == true, 'a trap without gear readings is followed to its stop')
wiresTick(50.5, { trkMap = { c = { al = -10, lat = 0, air = 0, rs = 20 } } })
check(not c3.wireDet, 'still rolling: no wire yet')
wiresTick(52, { trkMap = { c = { al = 20.1, lat = 0.5, air = 0, rs = 0.8 } } })
check(c3.wireDet == 3 and c3.wire == '3', 'stopped at 20.1 m: wire 3')
check(lines() == 'wires_valid=2 wires_lit=4', 'estimate: wire 3 lit ' .. lines())
wiresTick(60, { trkMap = { c = { al = 19.2, lat = 0.5, air = 0, rs = 0.3 } } })
check(lines() == 'wires_valid=2 wires_lit=4', 'pulled back a little: still lit')
wiresTick(62, { trkMap = { c = { al = 24, lat = 3, air = 0, rs = 3 } } })
check(lines() == 'wires_valid=2 wires_lit=4', 'taxiing out: lit while it retracts')
wiresTick(70.5, { trkMap = { c = { al = 40, lat = 10, air = 0, rs = 3 } } })
check(lines() == 'wires_valid=2 wires_lit=0' and state.feed.trackIds.c == nil, 'retracted after 8 s; the aircraft let go')
check(wireFromStop(-7.1) == 1 and wireFromStop(6.5) == 2 and wireFromStop(14.4) == 3 and wireFromStop(33) == 4, 'stop positions of the graded traps')

-- 4. not a Nimitz-class carrier: nothing
state.sel = { type = 'Forrestal' }
wiresTick(80, { trkMap = {} })
check(lines() == 'wires_valid=0 wires_lit=0', 'Forrestal: ' .. lines())
check(wirePendingAdd(80, { id = 4, key = 'd' }) == false, 'Forrestal: no estimate')

print(fail .. ' failure(s)')
if fail > 0 then error('failures') end

