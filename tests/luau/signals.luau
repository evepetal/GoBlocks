-- Events, connections and attributes.
-- expect-error: handler error
-- The AfterCancel rename below fires that erroring handler a second time.
-- expect-error: handler error
-- expect-error: re-entrancy depth
local part = Instance.new("Part", workspace)
assert(typeof(part.Changed) == "RBXScriptSignal")

-- Changed passes the property name; handlers run at once.
local changed = {}
local conn = part.Changed:Connect(function(prop) table.insert(changed, prop) end)
assert(typeof(conn) == "RBXScriptConnection" and conn.Connected)
part.Anchored = true
part.Transparency = 0.5
assert(table.find(changed, "Anchored") and table.find(changed, "Transparency"))
conn:Disconnect()
assert(not conn.Connected)
local count = #changed
part.Anchored = false
assert(#changed == count, "a disconnected handler must not run")

-- GetPropertyChangedSignal fires only for that property.
local sizeChanges = 0
part:GetPropertyChangedSignal("Size"):Connect(function() sizeChanges += 1 end)
part.Anchored = true
part.Size = Vector3.new(1, 1, 1)
assert(sizeChanges == 1)
assert(not pcall(function() part:GetPropertyChangedSignal("Bogus") end))

-- Once runs one time.
local onceCount = 0
part.Changed:Once(function() onceCount += 1 end)
part.Anchored = false
part.Anchored = true
assert(onceCount == 1)

-- ChildAdded and ChildRemoved pass the child.
local added, removed
workspace.ChildAdded:Connect(function(c) added = c end)
workspace.ChildRemoved:Connect(function(c) removed = c end)
local folder = Instance.new("Folder")
folder.Parent = workspace
assert(added == folder)
folder.Parent = nil
assert(removed == folder)

-- ValueBase.Changed passes the new value.
local nv = Instance.new("NumberValue")
local got
nv.Changed:Connect(function(v) got = v end)
nv.Value = 42
assert(got == 42)

-- Attributes.
part:SetAttribute("Speed", 16)
part:SetAttribute("Tag", "fast")
part:SetAttribute("Tint", Color3.new(1, 0, 0))
assert(part:GetAttribute("Speed") == 16 and part:GetAttribute("Tint") == Color3.new(1, 0, 0))
local attrs = part:GetAttributes()
assert(attrs.Speed == 16 and attrs.Tag == "fast")
local attrChanged, speedChanged
part.AttributeChanged:Connect(function(name) attrChanged = name end)
part:GetAttributeChangedSignal("Speed"):Connect(function() speedChanged = true end)
part:SetAttribute("Speed", 20)
assert(attrChanged == "Speed" and speedChanged)
part:SetAttribute("Speed", nil)
assert(part:GetAttribute("Speed") == nil)
assert(not pcall(function() part:SetAttribute("Bad", {}) end))

-- Wait yields until the event fires and returns its arguments.
task.delay(0.1, function() part.Name = "Renamed" end)
local prop = part.Changed:Wait()
assert(prop == "Name" and part.Name == "Renamed")

-- A handler that errors or waits does not affect the code that fired it.
part.Changed:Connect(function() error("handler error") end)
part.Changed:Connect(function() task.wait(1) end)
part.Locked = true
assert(part.Locked == true)

-- A handler that sets the property it watches is stopped with a script
-- error instead of recursing until the process crashes.
local loop = Instance.new("Part")
loop.Changed:Connect(function() loop.Transparency = math.random() end)
loop.Transparency = 0.5
assert(loop.Parent == nil)

-- A thread cancelled while in Wait is not resumed when the event fires.
local waiter = task.spawn(function() part.Changed:Wait() error("cancelled thread resumed") end)
task.cancel(waiter)
part.Name = "AfterCancel"

-- BrickColor.palette rejects indexes outside 0..127.
assert(not pcall(BrickColor.palette, -1))
print("done")
