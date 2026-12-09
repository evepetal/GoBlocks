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

-- At gimbal lock (the middle angle at 90 degrees) the first and last angles
-- turn about the same axis. The last is reported as 0, and building the
-- CFrame again from the angles gives the same rotation.
ox, oy, oz = CFrame.fromOrientation(math.pi / 2, 0.5, 0):ToOrientation()
assert(near(ox, math.pi / 2) and near(oy, 0.5) and near(oz, 0))
ox, oy, oz = CFrame.fromOrientation(math.pi / 2, 0.75, 0.5):ToOrientation()
assert(near(ox, math.pi / 2) and near(oy, 0.25) and near(oz, 0))
ox, oy, oz = CFrame.fromOrientation(-math.pi / 2, 0.75, 0.5):ToOrientation()
assert(near(ox, -math.pi / 2) and near(oy, 1.25) and near(oz, 0))
x, y, z = CFrame.Angles(0.75, math.pi / 2, 0.5):ToEulerAnglesXYZ()
assert(near(x, 1.25) and near(y, math.pi / 2) and near(z, 0))
x, y, z = CFrame.Angles(0.75, -math.pi / 2, 0.5):ToEulerAnglesXYZ()
assert(near(x, 0.25) and near(y, -math.pi / 2) and near(z, 0))
-- An exact quarter turn about Y and then X, as 12 numbers.
local exact = CFrame.new(0, 0, 0, 0, 1, 0, 0, 0, -1, -1, 0, 0)
ox, oy, oz = exact:ToOrientation()
assert(near(ox, math.pi / 2) and near(oy, math.pi / 2) and near(oz, 0))
-- Sweep both orders through and around the lock, on both sides.
for _, gap in {0, 1e-7, 1e-6, 1e-5, 1e-4, 1e-3, 1e-2, 0.1, 1} do
	for _, side in {1, -1} do
		for i = 0, 11 do
			local mid = side * (math.pi / 2 - gap)
			local first, last = i * 0.55 - 3, 2.9 - i * 0.47
			local yxz = CFrame.fromOrientation(mid, first, last)
			assert(CFrame.fromOrientation(yxz:ToOrientation()):FuzzyEq(yxz, 1e-4))
			local xyz = CFrame.Angles(first, mid, last)
			assert(CFrame.Angles(xyz:ToEulerAnglesXYZ()):FuzzyEq(xyz, 1e-4))
			-- The same again on a rotation built up by multiplying.
			local turned = CFrame.Angles(0.3, -1.1, 2) * (CFrame.Angles(0.3, -1.1, 2):Inverse() * yxz)
			assert(CFrame.fromOrientation(turned:ToOrientation()):FuzzyEq(turned, 1e-4))
			assert(CFrame.Angles(turned:ToEulerAnglesXYZ()):FuzzyEq(turned, 1e-4))
		end
	end
end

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
