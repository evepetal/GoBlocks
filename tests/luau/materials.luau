-- MaterialService finds variants by name and base material, and keeps one
-- override name per base material (design note 0035).
local service = game:GetService("MaterialService")

local brick = Instance.new("MaterialVariant")
brick.Name = "Old"
brick.BaseMaterial = Enum.Material.Brick
brick.Parent = service
local folder = Instance.new("Folder")
folder.Parent = service
local wood = Instance.new("MaterialVariant")
wood.Name = "Old"
wood.BaseMaterial = Enum.Material.Wood
wood.Parent = folder  -- found anywhere under the service

assert(service:GetMaterialVariant(Enum.Material.Brick, "Old") == brick)
assert(service:GetMaterialVariant(Enum.Material.Wood, "Old") == wood)
assert(service:GetMaterialVariant(Enum.Material.Slate, "Old") == nil)
assert(service:GetMaterialVariant(Enum.Material.Brick, "New") == nil)

assert(service:GetBaseMaterialOverride(Enum.Material.Brick) == "")
service:SetBaseMaterialOverride(Enum.Material.Brick, "Old")
assert(service.BrickName == "Old")
assert(service:GetBaseMaterialOverride("Brick") == "Old")
assert(not pcall(function() service:SetBaseMaterialOverride(Enum.Material.Neon, "Old") end))
assert(not pcall(function() service:GetBaseMaterialOverride(42) end))

assert(brick.StudsPerTile == 10 and brick.MaterialPattern == Enum.MaterialPattern.Regular)
local look = Instance.new("SurfaceAppearance")
assert(look.AlphaMode == Enum.AlphaMode.Overlay and look.Color == Color3.new(1, 1, 1))
print("done")
