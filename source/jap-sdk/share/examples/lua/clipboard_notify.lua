local win = jap.window{title = "Clipboard and notifications",
  width = 460, height = 320}

win:clear("#eef2f7")
win:text(24, 20, "Clipboard and notifications", "#182030", 2)
win:present()

local status = win:label{x = 24, y = 216, text = "Clipboard: (not read yet)"}
local box = win:textbox{x = 24, y = 72, width = 380, height = 36,
  text = "text to copy"}

win:button{x = 24, y = 124, width = 180, height = 38, label = "Copy text",
  on_click = function()
    jap.clipboard.set_text(box:get_text())
    status:set_text("Clipboard: copied")
    jap.notify("Clipboard", "Text copied from jap-lua", "low")
  end}

win:button{x = 220, y = 124, width = 180, height = 38, label = "Paste text",
  on_click = function()
    local text = jap.clipboard.get_text()
    status:set_text("Clipboard: " .. (text or "(empty)"))
    if text then box:set_text(text) end
  end}

win:button{x = 24, y = 172, width = 180, height = 38, label = "Copy files",
  on_click = function()
    jap.clipboard.set_files({"/usr/share/jap-sdk/README.txt"})
    local files = jap.clipboard.get_files()
    status:set_text("Clipboard files: " .. table.concat(files, ", "))
  end}

win:on_drop(function(ev)
  status:set_text("Dropped " .. ev.drop_format .. ": " .. ev.data)
end)

jap.run()
