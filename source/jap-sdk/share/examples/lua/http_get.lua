local url = arg[1] or "http://example.com/"
local body, status = jap.net.http_get(url)
if not body then
  print("http_get failed:", status)
  os.exit(1)
end
print("status:", status, "bytes:", #body)
print(body:sub(1, 400))
