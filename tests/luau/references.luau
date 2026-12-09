-- Reference properties and tree depth: nothing a script does here may
-- crash the engine.

-- A reference to an instance that only the reference held reads as nil once
-- the instance is gone, instead of pointing at freed memory.
local m = Instance.new("Model", workspace)
do
    local p = Instance.new("Part")
    m.PrimaryPart = p
end
for i = 1, 200000 do local t = {i, {}} end  -- let the collector run
local pp = m.PrimaryPart
assert(pp == nil or pp:IsA("Part"))

-- A reference to an instance that is still alive keeps working.
local held = Instance.new("Part", m)
m.PrimaryPart = held
assert(m.PrimaryPart == held)

-- Trees deeper than the engine's limit are refused with a normal error.
local cur = workspace
local ok, err = pcall(function()
    for i = 1, 200000 do cur = Instance.new("Folder", cur) end
end)
assert(not ok and string.find(err, "levels"), err)
workspace:ClearAllChildren()
print("done")
