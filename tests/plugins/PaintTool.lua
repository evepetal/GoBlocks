-- Compatibility plugin 3: a mouse tool. Activating it lets the user click a
-- part to colour it; deactivating ends the tool.
local History = game:GetService("ChangeHistoryService")

local toolbar = plugin:CreateToolbar("Paint")
local button = toolbar:CreateButton("PaintTool", "Colour parts by clicking", "", "Paint")

local mouse
local down

local function onDown()
	local target = mouse.Target
	if target and target:IsA("BasePart") then
		target.Color = Color3.fromRGB(255, 120, 40)
		History:SetWaypoint("Paint " .. target.Name)
		print("painted " .. target.Name)
	end
end

button.Click:Connect(function()
	if plugin:IsActivated() then
		plugin:Deactivate()
		return
	end
	plugin:Activate(true)
	button:SetActive(true)
	mouse = plugin:GetMouse()
	down = mouse.Button1Down:Connect(onDown)
end)

plugin.Deactivation:Connect(function()
	button:SetActive(false)
	if down then
		down:Disconnect()
		down = nil
	end
end)
