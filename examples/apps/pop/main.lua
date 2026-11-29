-- Pop for ESP-Watch OS: tap the lit circles before they fade.
-- 30 second rounds. A hit scores 1 and the game speeds up; tapping an empty spot costs 1.
-- After a round, tap the message to play again. Best score is saved.

local ROUND_MS = 30000
local SPOT, GAP = 112, 18
local SIZE = 3 * SPOT + 2 * GAP                     -- 372 px
local OFF, ON, HIT = 0x2C2C2E, 0xFF9F0A, 0x30D158

local best = storage.get("best", 0)
local info = ui.label("", {font = 20, align = "top", y = 6})
local board = ui.box({x = (ui.W - SIZE) // 2, y = 50, w = SIZE, h = SIZE})

local spots = {}
local playing, score, hits, misses = false, 0, 0, 0
local lit, lit_until, next_at, end_at, last_sec = nil, 0, 0, 0, -1
local window, tick = 1100, nil                      -- how long a target stays lit (ms)
local msg

local function show_info()
  if playing then
    local left = math.max(0, (end_at - watch.millis() + 999) // 1000)
    info:text("Score " .. score .. "      " .. left .. " s")
  else
    info:text(best > 0 and ("Best " .. best) or "")
  end
end

local function light(i, color)
  spots[i]:bg(color)
end

local function spawn(now)
  local i
  repeat i = math.random(1, 9) until i ~= lit
  lit, lit_until = i, now + window
  light(i, ON)
end

local function stop_round()
  playing = false
  if tick then timer.cancel(tick); tick = nil end
  if lit then light(lit, OFF); lit = nil end
  watch.keep_awake(false)
  watch.vibrate(250)
  local head
  if score > best then
    best = score
    storage.set("best", best)
    head = "New best: " .. score .. "!"
  else
    head = "Score " .. score
  end
  msg:text(head .. "\n" .. hits .. " hits, " .. misses .. " missed\n\nTap to play again"):show()
  show_info()
end

-- one 100 ms timer runs the whole round
local function step()
  local now = watch.millis()
  if now >= end_at then return stop_round() end
  if lit and now >= lit_until then                  -- too slow: it fades
    light(lit, OFF)
    lit = nil
    misses = misses + 1
    next_at = now + 250
  end
  if not lit and now >= next_at then spawn(now) end
  local sec = (end_at - now) // 1000
  if sec ~= last_sec then last_sec = sec; show_info() end
end

local function tap(i)
  if not playing then return end
  if i == lit then
    score, hits = score + 1, hits + 1
    light(i, HIT)
    lit = nil
    watch.vibrate(15)
    window = math.max(450, window - 35)             -- faster with every hit
    local now = watch.millis()
    next_at = now + 150
    timer.after(120, function() if lit ~= i then light(i, OFF) end end)
  else
    score = math.max(0, score - 1)
    watch.vibrate(60)
  end
  show_info()
end

local function new_round()
  for i = 1, 9 do light(i, OFF) end
  msg:hide()
  score, hits, misses, window, lit = 0, 0, 0, 1100, nil
  local now = watch.millis()
  end_at, next_at, last_sec = now + ROUND_MS, now + 600, -1
  playing = true
  watch.keep_awake(true)
  show_info()
  tick = timer.every(100, step)
end

for i = 1, 9 do
  local r, c = (i - 1) // 3, (i - 1) % 3
  local o = ui.box({parent = board, x = c * (SPOT + GAP), y = r * (SPOT + GAP),
                    w = SPOT, h = SPOT, radius = SPOT // 2, bg = OFF})
  -- react when the finger lands, not when it lifts (older firmware: on_click)
  if o.on_press then o:on_press(function() tap(i) end) else o:on_click(function() tap(i) end) end
  spots[i] = o
end

msg = ui.label("", {parent = board, align = "center", w = 320, font = 24, text_align = "center",
                    bg = 0x000000, radius = 16, pad = 18})
msg:on_click(new_round)
msg:text("POP\n\nTap the lit circles\nbefore they fade\n\nTap to start")
show_info()

function on_close() watch.keep_awake(false) end
