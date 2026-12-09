-- task library and the legacy globals. The runner steps 60 times a second.
local order = {}
task.spawn(function(a, b)
    table.insert(order, "spawn " .. a .. b)
end, "x", "y")
task.defer(function() table.insert(order, "defer") end)
table.insert(order, "main")

local start = time()
local waited = task.wait(0.5)
assert(waited >= 0.5 and time() - start >= 0.5, waited)
assert(table.concat(order, ",") == "spawn xy,main,defer", table.concat(order, ","))

-- task.wait() with no argument resumes on the next step.
local before = time()
task.wait()
assert(time() > before)

-- delay with arguments, and cancel.
local delayed
task.delay(0.1, function(v) delayed = v end, 42)
local cancelled = task.delay(0.1, function() error("should have been cancelled") end)
task.cancel(cancelled)
task.wait(0.2)
assert(delayed == 42)

-- A thread passed to task.spawn resumes with the arguments.
local co = coroutine.create(function(...) return ... end)
task.spawn(co, 1)
assert(coroutine.status(co) == "dead")

-- Legacy wait returns the time waited and elapsedTime().
local w, elapsed = wait(0.1)
assert(w >= 0.1 and elapsed > 0)
local legacy
spawn(function() legacy = true end)
task.wait()
assert(legacy)

-- Errors in other threads do not stop this one.
assert(not pcall(task.cancel, coroutine.running()))
print("done")
