local win = jap.window{title = "Counter", width = 400, height = 300}
local clicks = 0

win:clear("#eef2f7")
win:text(24, 20, "Counter", "#182030", 2)
win:present()

local status = win:label{x = 24, y = 80, text = "Clicks: 0"}
local echo = win:label{x = 24, y = 216, text = "Echo: (nothing yet)"}

win:button{x = 24, y = 116, width = 160, height = 38, label = "Click me",
  on_click = function()
    clicks = clicks + 1
    status:set_text("Clicks: " .. clicks)
    if clicks == 10 then
      jap.notify("Counter", "You reached 10 clicks", "normal")
    end
  end}

win:textbox{x = 24, y = 168, width = 320, height = 36,
  text = "type here and press Enter",
  on_enter = function(box)
    echo:set_text("Echo: " .. box:get_text())
  end}

win:on_mouse(function(ev)
  if ev.kind == "down" then
    print("mouse down at", ev.x, ev.y, "buttons", ev.buttons)
  end
end)

jap.run()
print("final clicks:", clicks)
