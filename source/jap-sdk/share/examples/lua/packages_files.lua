print("installed packages:")
for _, pkg in ipairs(jap.pkg.list()) do
  print(" ", pkg.name, pkg.version or "?", pkg.description or "")
end
print("lua-5.3 installed:", jap.pkg.installed("lua-5.3"))

local path = "/tmp/jap-sdk-example.txt"
assert(jap.fs.write(path, "written by jap-lua\n"))
print(path .. ":", jap.fs.read(path))
print("/usr/share/jap-sdk/examples/lua contains:")
for _, name in ipairs(jap.fs.list("/usr/share/jap-sdk/examples/lua")) do
  print(" ", name)
end
