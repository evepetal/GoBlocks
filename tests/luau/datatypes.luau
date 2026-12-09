-- The other data types.
local c = Color3.fromRGB(255, 128, 0)
assert(typeof(c) == "Color3" and c.R == 1 and math.abs(c.G - 128 / 255) < 1e-6)
assert(Color3.fromHex("#FF8000") == c)
assert(c:ToHex() == "ff8000")
local h, s, v = Color3.new(1, 0, 0):ToHSV()
assert(h == 0 and s == 1 and v == 1)
assert(Color3.new(0, 0, 0):Lerp(Color3.new(1, 1, 1), 0.5) == Color3.new(0.5, 0.5, 0.5))

local v2 = Vector2.new(3, 4)
assert(typeof(v2) == "Vector2" and v2.Magnitude == 5 and v2 * 2 == Vector2.new(6, 8))
assert(v2 + Vector2.one == Vector2.new(4, 5) and -v2 == Vector2.new(-3, -4))
assert(Vector2.xAxis:Cross(Vector2.yAxis) == 1)

local u = UDim2.new(0.5, 10, 1, -5)
assert(u.X.Scale == 0.5 and u.X.Offset == 10 and u.Height.Offset == -5)
assert(u + UDim2.fromOffset(5, 5) == UDim2.new(0.5, 15, 1, 0))
assert(UDim2.fromScale(1, 1) == UDim2.new(UDim.new(1, 0), UDim.new(1, 0)))
assert(tostring(UDim.new(0.5, 3)) == "0.5, 3")

local r = Rect.new(0, 0, 10, 20)
assert(r.Width == 10 and r.Height == 20 and r.Max == Vector2.new(10, 20))

local nr = NumberRange.new(1, 5)
assert(nr.Min == 1 and nr.Max == 5 and NumberRange.new(2).Max == 2)
assert(not pcall(NumberRange.new, 5, 1))

local ns = NumberSequence.new(0, 10)
assert(#ns.Keypoints == 2 and ns.Keypoints[2].Value == 10)
assert(not pcall(NumberSequence.new, {NumberSequenceKeypoint.new(0.5, 1)}))
local cs = ColorSequence.new(Color3.new(1, 0, 0), Color3.new(0, 0, 1))
assert(cs.Keypoints[1].Value == Color3.new(1, 0, 0) and cs.Keypoints[2].Time == 1)

local f = Faces.new(Enum.NormalId.Top, Enum.NormalId.Front)
assert(f.Top and f.Front and not f.Left)
local ax = Axes.new("X", Enum.NormalId.Top)
assert(ax.X and ax.Y and ax.Top and not ax.Z)

local ray = Ray.new(Vector3.zero, Vector3.new(10, 0, 0))
assert(ray:ClosestPoint(Vector3.new(5, 5, 0)) == Vector3.new(5, 0, 0))
assert(ray:Distance(Vector3.new(5, 5, 0)) == 5 and ray.Unit.Direction == Vector3.xAxis)

local reg = Region3.new(Vector3.new(0, 0, 0), Vector3.new(2, 4, 6))
assert(reg.Size == Vector3.new(2, 4, 6) and reg.CFrame.Position == Vector3.new(1, 2, 3))
assert(Vector3int16.new(1, 2, 3).Z == 3 and Vector3int16.new(40000, 0, 0).X == 32767)
assert(Vector2int16.new(5, 6) == Vector2int16.new(5, 6))

local pp = PhysicalProperties.new(1, 0.5, 0.2)
assert(pp.Density == 1 and pp.FrictionWeight == 1)
-- BrickColor: by number, name, palette index and nearest colour.
local grey = BrickColor.new(194)
assert(grey.Name == "Medium stone grey" and tostring(grey) == "Medium stone grey")
assert(grey.Color == Color3.fromRGB(163, 162, 165))
assert(BrickColor.new("Bright red").Number == 21 and BrickColor.Red() == BrickColor.new(21))
assert(BrickColor.new("not a colour") == grey and BrickColor.new(99999) == grey and BrickColor.new() == grey)
assert(BrickColor.new(Color3.fromRGB(242, 243, 243)) == BrickColor.White())
assert(BrickColor.new(0.95, 0.95, 0.95) == BrickColor.White())
assert(BrickColor.palette(87) == BrickColor.White())
assert(not pcall(BrickColor.palette, 128))
assert(typeof(BrickColor.random()) == "BrickColor")
local part = Instance.new("Part")
part.BrickColor = BrickColor.new("Bright red")
assert(part.BrickColor.Name == "Bright red")

-- Random is reproducible from a seed.
local a, b = Random.new(42), Random.new(42)
for _ = 1, 10 do assert(a:NextNumber() == b:NextNumber()) end
for _ = 1, 100 do
    local n = a:NextInteger(1, 6)
    assert(n >= 1 and n <= 6 and n == math.floor(n))
end
assert(math.abs(a:NextUnitVector().Magnitude - 1) < 1e-5)
local copy = a:Clone()
assert(copy:NextNumber() == a:NextNumber())

-- Data types are values: their fields cannot be assigned.
assert(not pcall(function() local x = Color3.new() x.R = 1 end))
print("done")
