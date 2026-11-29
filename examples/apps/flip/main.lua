-- Flip for ESP-Watch OS: a tile puzzle.
-- Tapping a tile flips it AND the tiles above, below, left and right of it.
-- Turn every tile dark to win. Each puzzle is made by scrambling a solved board,
-- so it can always be solved. Tap the level label for a new puzzle.

local N, TILE, GAP = 5, 68, 8
local SIZE = N * TILE + (N - 1) * GAP               -- 372 px
local LIT, DARK = 0xFFD60A, 0x2C2C2E

local level = storage.get("level", 1)               -- puzzles solved + 1
local info = ui.label("", {font = 20, align = "top", y = 6})
local board = ui.box({x = (ui.W - SIZE) // 2, y = 50, w = SIZE, h = SIZE})

local on, tiles = {}, {}
local moves, playing = 0, false
local msg

local function idx(r, c) return r * N + c + 1 end

local function show_info()
  info:text("Level " .. level .. "      Moves " .. moves)
end

local function paint(i) tiles[i]:bg(on[i] and LIT or DARK) end

local function toggle_cross(i, draw)
  local r, c = (i - 1) // N, (i - 1) % N
  for _, d in ipairs({{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}}) do
    local rr, cc = r + d[1], c + d[2]
    if rr >= 0 and rr < N and cc >= 0 and cc < N then
      local j = idx(rr, cc)
      on[j] = not on[j]
      if draw then paint(j) end
    end
  end
end

local function solved()
  for i = 1, N * N do if on[i] then return false end end
  return true
end

local function new_puzzle()
  for i = 1, N * N do on[i] = false end
  -- scramble with random presses; more presses on higher levels (from 3 up to 12)
  local presses = math.min(12, 2 + level)
  repeat
    for _ = 1, presses do toggle_cross(math.random(1, N * N), false) end
  until not solved()
  for i = 1, N * N do paint(i) end
  moves, playing = 0, true
  msg:hide()
  show_info()
  watch.keep_awake(true)
end

local function tap(i)
  if not playing then return end
  toggle_cross(i, true)
  moves = moves + 1
  watch.vibrate(10)
  show_info()
  if solved() then
    playing = false
    watch.keep_awake(false)
    watch.vibrate(200)
    level = level + 1
    storage.set("level", level)
    timer.after(400, function()
      msg:text("Solved in " .. moves .. " moves!\n\nTap for level " .. level):show()
    end)
  end
end

for i = 1, N * N do
  local r, c = (i - 1) // N, (i - 1) % N
  tiles[i] = ui.box({parent = board, x = c * (TILE + GAP), y = r * (TILE + GAP),
                     w = TILE, h = TILE, radius = 12, bg = DARK})
  tiles[i]:on_click(function() tap(i) end)
  on[i] = false
end

msg = ui.label("", {parent = board, align = "center", w = 320, font = 24, text_align = "center",
                    bg = 0x000000, radius = 16, pad = 18})
msg:on_click(new_puzzle)
info:on_click(function()                            -- stuck? a new puzzle on the same level
  if playing then new_puzzle() end
end)
msg:text("FLIP\n\nA tap flips a tile and\nits neighbours.\nMake them all dark.\n\nTap to start")
show_info()

function on_close() watch.keep_awake(false) end
