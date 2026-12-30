local win = jap.window{title = "Hello", width = 420, height = 260}

win:clear("#eef2f7")
win:round_rect(24, 24, 372, 120, 12, "white", "#b4c0d2")
win:circle(80, 84, 30, "orange")
win:circle(150, 84, 30, "blue", false)
win:line(210, 54, 360, 114, "red")
win:line(360, 54, 210, 114, "green")
win:text(24, 164, "Hello from jap-lua", "#182030", 2)
win:text(24, 204, "Close the window or press Esc.", "gray")
win:present()

win:on_key(function(ev)
  if ev.key == 27 then win:close() end
end)

jap.run()
print("bye")
