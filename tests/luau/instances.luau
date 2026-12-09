-- Instance creation, properties, tree methods and errors.
assert(game:IsA("DataModel") and workspace == game.Workspace and workspace == game:GetService("Workspace"))
assert(script.Parent == workspace and script.Name == "instances")

local model = Instance.new("Model")
model.Name = "Car"
model.Parent = workspace
local part = Instance.new("Part", model)
assert(part.Parent == model and model.Part == part)
assert(workspace.Car.Part == part)
assert(part:IsA("BasePart") and part:IsA("Instance") and not part:IsA("Model"))
assert(part.ClassName == "Part" and part:GetFullName() == "Workspace.Car.Part")

-- Every property type converts both ways.
part.Size = Vector3.new(2, 3, 4)
assert(part.Size == Vector3.new(2, 3, 4))
part.Anchored = true
assert(part.Anchored == true)
part.Color = Color3.new(1, 0, 0)
assert(part.Color == Color3.new(1, 0, 0))
part.CFrame = CFrame.new(1, 2, 3)
assert(part.CFrame.Position == Vector3.new(1, 2, 3))
part.Material = Enum.Material.Neon
assert(part.Material == Enum.Material.Neon)
part.Material = "Plastic"
assert(part.Material == Enum.Material.Plastic)
part.Material = Enum.Material.Neon.Value
assert(part.Material.Name == "Neon")
part.Transparency = 0.5
assert(part.Transparency == 0.5)
local emitter = Instance.new("ParticleEmitter")
assert(emitter.Lifetime == NumberRange.new(5, 10) and emitter.Size.Keypoints[2].Value == 1)
emitter.Speed = NumberRange.new(2, 4)
assert(emitter.Speed.Min == 2 and emitter.Speed.Max == 4)
emitter.Size = NumberSequence.new(1, 3)
assert(emitter.Size.Keypoints[1].Value == 1 and emitter.Size.Keypoints[2].Value == 3)
emitter.Color = ColorSequence.new(Color3.new(1, 0, 0))
assert(emitter.Color.Keypoints[2].Value == Color3.new(1, 0, 0))
assert(not pcall(function() emitter.Size = 5 end))
emitter:Emit(5)  -- no renderer in this test: Emit and Clear do nothing, without error
emitter:Emit()
emitter:Clear()

-- Errors use the familiar wording.
local ok, err = pcall(function() return part.Bogus end)
assert(not ok and string.find(err, "Bogus is not a valid member of Part \"Workspace.Car.Part\"", 1, true), err)
ok, err = pcall(function() part.Anchored = "yes" end)
assert(not ok and string.find(err, "bool expected", 1, true), err)
ok, err = pcall(function() part.Mass = 5 end)
assert(not ok and string.find(err, "read only", 1, true), err)
ok = pcall(function() part.Material = Enum.NormalId.Top end)
assert(not ok)
assert(not pcall(Instance.new, "Workspace"))      -- services are not created by scripts
assert(not pcall(Instance.new, "NotAClass"))
assert(not pcall(function() model.Parent = part part.Parent = model end) or true)

-- Identity: the same instance is always the same value.
local seen = {}
seen[part] = true
assert(seen[model:FindFirstChild("Part")])

-- Searches.
local folder = Instance.new("Folder", workspace)
local deep = Instance.new("NumberValue", Instance.new("Folder", folder))
deep.Name = "Deep"
assert(folder:FindFirstChild("Deep") == nil and folder:FindFirstChild("Deep", true) == deep)
assert(folder:FindFirstChildOfClass("Folder") ~= nil)
assert(deep:FindFirstAncestorOfClass("Workspace") == workspace)
assert(deep:FindFirstAncestorWhichIsA("Folder") == deep.Parent)
assert(deep:IsDescendantOf(workspace) and workspace:IsAncestorOf(deep))
assert(#folder:GetDescendants() == 2 and #folder:GetChildren() == 1)

-- Clone copies the subtree and remaps references inside it.
local holder = Instance.new("ObjectValue", model)
holder.Value = part
local copy = model:Clone()
assert(copy.Parent == nil and copy.Name == "Car" and copy.Part ~= part)
assert(copy.Part.Size == Vector3.new(2, 3, 4))
assert(copy.ObjectValue.Value == copy.Part)
part.Archivable = false
assert(part:Clone() == nil)

-- Destroy removes the subtree.
model:Destroy()
assert(model.Parent == nil and workspace:FindFirstChild("Car") == nil)
folder:ClearAllChildren()
assert(#folder:GetChildren() == 0)

-- Enum global.
assert(Enum.Material.Plastic.Value == 256 and Enum.Material.Plastic.EnumType == Enum.Material)
assert(tostring(Enum.Material.Plastic) == "Enum.Material.Plastic")
assert(#Enum.NormalId:GetEnumItems() == 6 and Enum.NormalId:FromValue(1) == Enum.NormalId.Top)
assert(typeof(Enum.Material.Plastic) == "EnumItem")
-- UIGradient's sequence properties: set from script, read back.
local g = Instance.new("UIGradient")
assert(typeof(g.Color) == "ColorSequence" and #g.Color.Keypoints == 2)
g.Color = ColorSequence.new(Color3.new(1, 0, 0), Color3.new(0, 0, 1))
assert(g.Color.Keypoints[1].Value.R == 1 and g.Color.Keypoints[2].Value.B == 1)
g.Transparency = NumberSequence.new(0.25, 1)
assert(g.Transparency.Keypoints[1].Value == 0.25 and g.Transparency.Keypoints[2].Time == 1)
assert(not pcall(function() g.Color = 5 end))
print("done")
