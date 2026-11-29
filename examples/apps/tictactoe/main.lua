-- Tic-Tac-Toe for ESP-Watch OS: you (X) against the watch (O).
-- Tap a square to play. Who starts alternates every game. After a game, tap the
-- message to play again. Wins, losses and draws are saved.

local CELL, GAP = 120, 10
local SIZE = 3 * CELL + 2 * GAP                     -- 380 px
local EMPTY_BG, X_COLOR, O_COLOR = 0x2C2C2E, ui.accent(), 0xFF9F0A
local LINES = {{1,2,3},{4,5,6},{7,8,9},{1,4,7},{2,5,8},{3,6,9},{1,5,9},{3,5,7}}

local score = storage.get("score", {w = 0, l = 0, d = 0})
local info = ui.label("", {font = 20, align = "top", y = 6})
local board = ui.box({x = (ui.W - SIZE) // 2, y = 44, w = SIZE, h = SIZE})

local cells, btns = {}, {}
local playing, busy, you_start = false, false, true
local msg

local function show_info(text)
  info:text(text or ("You " .. score.w .. "   Watch " .. score.l .. "   Draw " .. score.d))
end

local function winner(b)
  for _, l in ipairs(LINES) do
    local v = b[l[1]]
    if v ~= "" and v == b[l[2]] and v == b[l[3]] then return v, l end
  end
  for i = 1, 9 do if b[i] == "" then return nil end end
  return "draw"
end

local function put(i, who)
  cells[i] = who
  btns[i]:text(who):color(who == "X" and X_COLOR or O_COLOR)
end

-- the watch: win if it can, else block you, else centre, else a corner, else anything.
-- Good, but a fork (two threats at once) still beats it.
local function watch_move()
  for _, who in ipairs({"O", "X"}) do
    for _, l in ipairs(LINES) do
      local mine, free = 0, nil
      for _, i in ipairs(l) do
        if cells[i] == who then mine = mine + 1 elseif cells[i] == "" then free = i end
      end
      if mine == 2 and free then return free end
    end
  end
  if cells[5] == "" then return 5 end
  local corners = {}
  for _, i in ipairs({1, 3, 7, 9}) do if cells[i] == "" then corners[#corners + 1] = i end end
  if #corners > 0 then return corners[math.random(#corners)] end
  local free = {}
  for i = 1, 9 do if cells[i] == "" then free[#free + 1] = i end end
  return free[math.random(#free)]
end

local function game_over(result, line)
  playing = false
  if line then
    for _, i in ipairs(line) do btns[i]:bg(result == "X" and 0x1E3A2A or 0x3A2A1E) end
  end
  local text
  if result == "X" then
    score.w = score.w + 1; text = "You win!"; watch.vibrate(200)
  elseif result == "O" then
    score.l = score.l + 1; text = "The watch wins"; watch.vibrate(60)
  else
    score.d = score.d + 1; text = "Draw"
  end
  storage.set("score", score)
  show_info()
  timer.after(600, function() msg:text(text .. "\n\nTap to play again"):show() end)
  watch.keep_awake(false)
end

local function check()
  local r, line = winner(cells)
  if r then game_over(r, line) return true end
  return false
end

local function watch_turn()
  busy = true
  show_info("Watch is thinking...")
  timer.after(450, function()
    if not playing then return end
    put(watch_move(), "O")
    busy = false
    if not check() then show_info("Your turn") end
  end)
end

local function tap(i)
  if not playing or busy or cells[i] ~= "" then return end
  put(i, "X")
  watch.vibrate(15)
  if not check() then watch_turn() end
end

local function new_game()
  for i = 1, 9 do
    cells[i] = ""
    btns[i]:text(""):bg(EMPTY_BG)
  end
  msg:hide()
  playing, busy = true, false
  watch.keep_awake(true)
  if you_start then show_info("Your turn") else watch_turn() end
  you_start = not you_start
end

for i = 1, 9 do
  local r, c = (i - 1) // 3, (i - 1) % 3
  btns[i] = ui.button("", function() tap(i) end, {
    parent = board, x = c * (CELL + GAP), y = r * (CELL + GAP),
    w = CELL, h = CELL, font = 48, radius = 16, bg = EMPTY_BG,
  })
  cells[i] = ""
end

msg = ui.label("", {parent = board, align = "center", w = 300, font = 24, text_align = "center",
                    bg = 0x000000, radius = 16, pad = 18})
msg:on_click(new_game)
msg:text("TIC-TAC-TOE\n\nYou are X\n\nTap to start")
show_info()

function on_close() watch.keep_awake(false) end
