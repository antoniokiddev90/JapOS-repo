local win = jap.window{title = "Animation", width = 480, height = 320}
local x, y = 60, 60
local vx, vy = 4, 3
local paused = false

local function draw()
  win:clear("#101828")
  win:circle(x, y, 24, "orange")
  win:circle(x, y, 10, "yellow")
  win:text(16, 288, paused and "paused - click or space to resume"
    or "click or space to pause, Esc to quit", "white")
  win:present()
end

jap.every(33, function()
  if paused then return end
  x = x + vx
  y = y + vy
  if x < 28 or x > win.width - 28 then vx = -vx end
  if y < 28 or y > win.height - 52 then vy = -vy end
  draw()
end)

win:on_mouse(function(ev)
  if ev.kind == "down" then
    paused = not paused
    draw()
  end
end)

win:on_key(function(ev)
  if ev.key == 27 then win:close() end
  if ev.char == " " then
    paused = not paused
    draw()
  end
end)

draw()
jap.run()
