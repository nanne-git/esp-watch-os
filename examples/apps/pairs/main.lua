-- Pairs for ESP-Watch OS: a memory game.
-- Tap two tiles to turn them over. Same symbol: they stay open. Find all 8 pairs
-- in as few moves as you can. After a game, tap the message to play again.

local SYMS   = {"bell", "call", "mail", "audio", "image", "gps", "charge", "wifi"}
local COLORS = {0xFF453A, 0x30D158, 0x0A84FF, 0xFF9F0A, 0xBF5AF2, 0x64D2FF, 0xFFD60A, 0xFF375F}
local BACK, DONE_ALPHA = 0x2C2C2E, 120
local N, TILE, GAP = 4, 88, 8
local SIZE = N * TILE + (N - 1) * GAP              -- 376 px

local best = storage.get("best", 0)                 -- fewest moves, 0 = not played yet
local info = ui.label("", {font = 20, align = "top", y = 6})
local board = ui.box({x = (ui.W - SIZE) // 2, y = 44, w = SIZE, h = SIZE})

local tiles = {}                                    -- {btn, value, open, done}
local first, lock, moves, found, playing = nil, false, 0, 0, false

local function show_info()
  local b = best > 0 and ("   Best " .. best) or ""
  info:text("Moves " .. moves .. b)
end

local function face_down(t)
  t.open = false
  t.btn:text(""):bg(BACK):set({opacity = 255})
end

local function face_up(t)
  t.open = true
  t.btn:text(ui.icon(SYMS[t.value])):bg(COLORS[t.value])
end

local msg                                            -- created after the tiles: drawn on top

local function new_game()
  local deck = {}
  for v = 1, #SYMS do deck[#deck + 1] = v; deck[#deck + 1] = v end
  for i = #deck, 2, -1 do                           -- shuffle
    local j = math.random(1, i)
    deck[i], deck[j] = deck[j], deck[i]
  end
  for i, t in ipairs(tiles) do
    t.value, t.done = deck[i], false
    face_down(t)
  end
  first, lock, moves, found, playing = nil, false, 0, 0, true
  msg:hide()
  show_info()
  watch.keep_awake(true)
end

local function finish()
  playing = false
  watch.keep_awake(false)
  watch.vibrate(200)
  local text
  if best == 0 or moves < best then
    best = moves
    storage.set("best", best)
    text = "New best!\n" .. moves .. " moves"
  else
    text = "All pairs found\n" .. moves .. " moves"
  end
  msg:text(text .. "\n\nTap to play again"):show()
  show_info()
end

local function tap(i)
  local t = tiles[i]
  if not playing or lock or t.open or t.done then return end
  face_up(t)
  if not first then
    first = t
    return
  end
  moves = moves + 1
  local a, b = first, t
  first = nil
  if a.value == b.value then
    a.done, b.done = true, true
    found = found + 1
    watch.vibrate(30)
    timer.after(300, function()                     -- dim found pairs a little
      a.btn:set({opacity = DONE_ALPHA})
      b.btn:set({opacity = DONE_ALPHA})
    end)
    if found == #SYMS then finish() return end
  else
    lock = true
    timer.after(700, function()
      face_down(a)
      face_down(b)
      lock = false
    end)
  end
  show_info()
end

for i = 1, N * N do
  local r, c = (i - 1) // N, (i - 1) % N
  local btn = ui.button("", function() tap(i) end, {
    parent = board, x = c * (TILE + GAP), y = r * (TILE + GAP),
    w = TILE, h = TILE, font = 36, radius = 14, bg = BACK,
  })
  tiles[i] = {btn = btn, value = 1, open = false, done = false}
end

msg = ui.label("", {parent = board, align = "center", w = 300, font = 24, text_align = "center",
                    bg = 0x000000, radius = 16, pad = 18})
msg:on_click(new_game)
msg:text("PAIRS\n\nFind the 8 matching pairs\n\nTap to start")
show_info()

function on_close() watch.keep_awake(false) end
