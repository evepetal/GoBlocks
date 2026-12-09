-- Humanoid states and health as scripts see them (design note 0017). Play
-- moves states each step; here only the script side changes them.
local h = Instance.new("Humanoid", workspace)
assert(h:GetState() == Enum.HumanoidStateType.None)

-- The engine-only state properties are not visible to scripts.
assert(not pcall(function() return h.State end))
assert(not pcall(function() return h.RunSpeed end))

local changes = {}
h.StateChanged:Connect(function(old, new) table.insert(changes, {old, new}) end)
local jumping = {}
h.Jumping:Connect(function(active) table.insert(jumping, active) end)
h:ChangeState(Enum.HumanoidStateType.Jumping)
assert(h:GetState() == Enum.HumanoidStateType.Jumping)
assert(#changes == 1 and changes[1][1] == Enum.HumanoidStateType.None)
assert(changes[1][2] == Enum.HumanoidStateType.Jumping)
h:ChangeState("Freefall")
assert(#jumping == 2 and jumping[1] == true and jumping[2] == false)

-- A disabled state is never entered; numbers and names work too.
local enabledChanges = {}
h.StateEnabledChanged:Connect(function(s, on) table.insert(enabledChanges, {s, on}) end)
assert(h:GetStateEnabled(Enum.HumanoidStateType.Climbing))
h:SetStateEnabled(12, false)
assert(not h:GetStateEnabled("Climbing"))
assert(#enabledChanges == 1 and enabledChanges[1][1] == Enum.HumanoidStateType.Climbing and enabledChanges[1][2] == false)
h:ChangeState(Enum.HumanoidStateType.Climbing)
assert(h:GetState() == Enum.HumanoidStateType.Freefall)
assert(not pcall(function() h:ChangeState(Enum.Material.Plastic) end))

-- TakeDamage lowers Health and fires HealthChanged.
local healths = {}
h.HealthChanged:Connect(function(v) table.insert(healths, v) end)
h:TakeDamage(30)
assert(h.Health == 70 and healths[1] == 70)

-- Died fires once, and a dead humanoid stays dead.
local died = 0
h.Died:Connect(function() died += 1 end)
h:ChangeState(Enum.HumanoidStateType.Dead)
h:ChangeState(Enum.HumanoidStateType.Dead)
h:ChangeState(Enum.HumanoidStateType.Running)
assert(died == 1 and h:GetState() == Enum.HumanoidStateType.Dead)

-- Events Animate-style scripts connect to all exist.
for _, name in {"Running", "FreeFalling", "Climbing", "Swimming", "Seated", "PlatformStanding",
                "FallingDown", "GettingUp", "Ragdoll"} do
	assert(typeof(h[name]) == "RBXScriptSignal", name)
end
print("done")
