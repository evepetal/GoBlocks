-- CFrame construction, composition and decomposition.
local function near(a, b) return math.abs(a - b) < 1e-4 end
local function vnear(a, b) return (a - b).Magnitude < 1e-4 end

local c = CFrame.new(1, 2, 3)
assert(typeof(c) == "CFrame")
assert(c.Position == Vector3.new(1, 2, 3) and c.X == 1)
assert(c * Vector3.new(1, 1, 1) == Vector3.new(2, 3, 4))
assert(CFrame.identity == CFrame.new())
assert(CFrame.identity.LookVector == Vector3.new(0, 0, -1))

-- Rotation by 90 degrees about Y turns the look vector towards -X.
local r = CFrame.Angles(0, math.rad(90), 0)
assert(vnear(r.LookVector, Vector3.new(-1, 0, 0)))
assert(vnear(r * Vector3.new(1, 0, 0), Vector3.new(0, 0, -1)))

-- Inverse undoes the transform.
local t = CFrame.new(5, 0, 0) * CFrame.Angles(0.3, 0.2, 0.1)
assert((t * t:Inverse()):FuzzyEq(CFrame.identity, 1e-4))
assert(vnear(t:PointToObjectSpace(t:PointToWorldSpace(Vector3.new(1, 2, 3))), Vector3.new(1, 2, 3)))
assert(t:ToObjectSpace(t):FuzzyEq(CFrame.identity, 1e-4))

-- Euler angles round trip in both orders.
local x, y, z = CFrame.fromEulerAnglesXYZ(0.1, 0.2, 0.3):ToEulerAnglesXYZ()
assert(near(x, 0.1) and near(y, 0.2) and near(z, 0.3))
local ox, oy, oz = CFrame.fromOrientation(0.4, 0.5, 0.6):ToOrientation()
assert(near(ox, 0.4) and near(oy, 0.5) and near(oz, 0.6))

-- lookAt points the look vector at the target.
local look = CFrame.lookAt(Vector3.new(0, 0, 0), Vector3.new(10, 0, 0))
assert(vnear(look.LookVector, Vector3.new(1, 0, 0)))
assert(vnear(look.UpVector, Vector3.new(0, 1, 0)))

-- Quaternion and 12-number forms.
local q = CFrame.new(0, 0, 0, 0, math.sin(math.pi / 4), 0, math.cos(math.pi / 4))
assert(q:FuzzyEq(CFrame.Angles(0, math.pi / 2, 0), 1e-4))
local comps = {t:GetComponents()}
assert(#comps == 12)
assert(CFrame.new(table.unpack(comps)) == t)

-- Axis-angle round trip and lerp halfway.
local axis, angle = CFrame.fromAxisAngle(Vector3.new(0, 0, 1), 1.2):ToAxisAngle()
assert(vnear(axis, Vector3.zAxis) and near(angle, 1.2))
local half = CFrame.new():Lerp(CFrame.new(10, 0, 0) * CFrame.Angles(0, 1, 0), 0.5)
assert(vnear(half.Position, Vector3.new(5, 0, 0)))
assert(half.Rotation:FuzzyEq(CFrame.Angles(0, 0.5, 0), 1e-4))
assert((c + Vector3.new(1, 0, 0)).X == 2 and (c - Vector3.new(1, 0, 0)).X == 0)
print("done")
