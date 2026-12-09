-- Sound methods and the events they fire. Playing itself (time, Ended)
-- is engine/sound's job and is tested in tests/test_sound.cpp.
local s = Instance.new("Sound")
s.Parent = workspace
local fired = {}
for _, name in { "Played", "Paused", "Resumed", "Stopped" } do
	s[name]:Connect(function(id)
		table.insert(fired, name .. ":" .. tostring(id))
	end)
end
s.SoundId = "sounds/beep.ogg"

s.TimePosition = 2
s:Play()
assert(s.Playing == true and s.TimePosition == 0, "Play starts from the beginning")
s.TimePosition = 1
s:Pause()
assert(s.Playing == false and s.TimePosition == 1, "Pause keeps the position")
s:Resume()
assert(s.Playing == true and s.TimePosition == 1, "Resume carries on")
s:Stop()
assert(s.Playing == false and s.TimePosition == 0, "Stop rewinds")

task.wait()
assert(table.concat(fired, ",") == "Played:sounds/beep.ogg,Paused:sounds/beep.ogg,Resumed:sounds/beep.ogg,Stopped:sounds/beep.ogg",
	table.concat(fired, ","))

-- The events scripts wait on exist too.
assert(typeof(s.Ended) == "RBXScriptSignal")
assert(typeof(s.DidLoop) == "RBXScriptSignal")
assert(typeof(s.Loaded) == "RBXScriptSignal")

local g = Instance.new("SoundGroup")
g.Parent = game:GetService("SoundService")
s.SoundGroup = g
assert(s.SoundGroup == g and g.Volume == 0.5)
print("done")
