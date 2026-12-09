-- Global functions besides the task library.
assert(typeof(1) == "number" and typeof(Vector3.zero) == "Vector3" and typeof(workspace) == "Instance")
assert(typeof(Color3.new()) == "Color3" and type(Vector3.zero) == "vector")
assert(type(tick()) == "number" and type(elapsedTime()) == "number" and time() >= 0)
assert(type(version()) == "string")
assert(collectgarbage("count") > 0)
assert(not pcall(collectgarbage, "collect"))
assert(ypcall(function() end))
assert(debug.traceback and debug.profilebegin and debug.profileend)
-- Each script has its own globals but the same libraries.
myGlobal = 1
assert(myGlobal == 1 and getfenv().myGlobal == 1)
assert(not pcall(function() string.custom = 1 end))
warn("warn goes to the output as a warning")
print("done")
