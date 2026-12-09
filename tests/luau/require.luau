-- require() of ModuleScripts: caching, yielding modules and errors.
-- expect-error: broken module
-- expect-error: Recursive require detected
local storage = game:GetService("ReplicatedStorage")

local counter = Instance.new("ModuleScript")
counter.Name = "Counter"
counter.Source = [[
    local n = 0
    return { next = function() n += 1 return n end, parent = script.Parent }
]]
counter.Parent = storage
local a = require(counter)
local b = require(storage.Counter)
assert(a == b, "modules are cached")
assert(a.next() == 1 and b.next() == 2 and a.parent == storage)

-- A module that yields while loading: require waits for it.
local slow = Instance.new("ModuleScript", storage)
slow.Source = "task.wait(0.2) return 'slow value'"
assert(require(slow) == "slow value")

-- Modules see each other through require.
local user = Instance.new("ModuleScript", storage)
user.Source = "return require(script.Parent.Counter).next() * 10"
assert(require(user) == 30)

local broken = Instance.new("ModuleScript", storage)
broken.Source = "error('broken module')"
local ok, err = pcall(require, broken)
assert(not ok and string.find(err, "error while loading"), err)

local two = Instance.new("ModuleScript", storage)
two.Source = "return 1, 2"
ok, err = pcall(require, two)
assert(not ok and string.find(err, "exactly one value"), err)

local loop = Instance.new("ModuleScript", storage)
loop.Name = "Loop"
loop.Source = "return require(script)"
ok, err = pcall(require, loop)
assert(not ok and string.find(err, "error while loading"), err)

assert(not pcall(require, workspace))
print("done")
