-- Lighting's clock and sun, as measured in Studio (research/studio-observations.md §2).
local lighting = game:GetService("Lighting")

lighting.ClockTime = 6.5
assert(lighting.TimeOfDay == "06:30:00")
assert(lighting:GetMinutesAfterMidnight() == 390)
lighting:SetMinutesAfterMidnight(18 * 60 + 45)
assert(lighting.ClockTime == 18.75 and lighting.TimeOfDay == "18:45:00")
lighting.TimeOfDay = "25:61:00"
assert(lighting.ClockTime * 60 == 121)
lighting.ClockTime = 25
assert(lighting.ClockTime == 0)
assert(not pcall(function() lighting.TimeOfDay = "abc" end))

local function near(a, b) return (a - b).Magnitude < 1e-4 end
lighting.GeographicLatitude = 23.5
lighting.ClockTime = 6
assert(near(lighting:GetSunDirection(), Vector3.new(1, 0, 0)))
lighting.ClockTime = 12
assert(near(lighting:GetSunDirection(), Vector3.new(0, 1, 0)))
assert(near(lighting:GetMoonDirection(), Vector3.new(0, -1, 0)))
assert(lighting:GetMoonPhase() == 0.75)
print("done")
