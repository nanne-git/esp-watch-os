-- Reflex for ESP-Watch OS: how fast are you?
-- Tap to start, wait for the screen to turn green, then tap as fast as you can.
-- Tapping too early is a false start. Your best time and the average of the last 5 are saved.

local IDLE, WAIT, GO = 0x1C1C1E, 0x8E1B16, 0x1F7A35

local best = storage.get("best", 0)                 -- ms, 0 = none yet
local recent = storage.get("recent", {})            -- last 5 times

local pad = ui.box({x = 12, y = 8, w = ui.W - 24, h = ui.H - 16, radius = 24, bg = IDLE})
local big = ui.label("", {parent = pad, align = "center", y = -30, font = 48, text_align = "center"})
local small = ui.label("", {parent = pad, align = "center", y = 50, w = ui.W - 60, font = 20,
                            text_align = "center", color = 0xC7C7CC})
local stats = ui.label("", {parent = pad, align = "bottom", y = -20, font = 18, color = 0x8E8E93})

local state, go_at, wait_timer = "idle", 0, nil

local function show_stats()
  local parts = {}
  if best > 0 then parts[#parts + 1] = "Best " .. best .. " ms" end
  if #recent > 0 then
    local sum = 0
    for _, v in ipairs(recent) do sum = sum + v end
    parts[#parts + 1] = "Average (last " .. #recent .. ") " .. (sum // #recent) .. " ms"
  end
  stats:text(table.concat(parts, "     "))
end

local function idle(title, sub)
  state = "idle"
  pad:bg(IDLE)
  big:text(title)
  small:text(sub)
  show_stats()
  watch.keep_awake(false)
end

local function start()
  state = "wait"
  pad:bg(WAIT)
  big:text("Wait...")
  small:text("Tap when it turns green")
  watch.keep_awake(true)
  wait_timer = timer.after(math.random(1500, 4500), function()
    wait_timer = nil
    if state ~= "wait" then return end
    state = "go"
    pad:bg(GO)
    big:text("TAP!")
    small:text("")
    go_at = watch.millis()
  end)
end

local function result(ms)
  table.insert(recent, ms)
  while #recent > 5 do table.remove(recent, 1) end
  storage.set("recent", recent)
  local title = ms .. " ms"
  local sub
  if best == 0 or ms < best then
    best = ms
    storage.set("best", best)
    sub = "New best!\nTap to try again"
    watch.vibrate(150)
  else
    sub = (ms < 250 and "Very fast!" or ms < 350 and "Good" or "Keep practising") .. "\nTap to try again"
  end
  idle(title, sub)
end

-- on_press: the moment the finger lands (on_click waits for it to lift, ~100 ms later);
-- older firmware only has on_click
local function on_tap()
  if state == "idle" then
    start()
  elseif state == "wait" then
    if wait_timer then timer.cancel(wait_timer); wait_timer = nil end
    watch.vibrate(300)
    idle("Too soon!", "Wait for green\nTap to try again")
  elseif state == "go" then
    result(watch.millis() - go_at)
  end
end
if pad.on_press then pad:on_press(on_tap) else pad:on_click(on_tap) end

idle("REFLEX", "Tap to start")

function on_close() watch.keep_awake(false) end
