-- Compatibility plugin 2: renames the selection with a numbered prefix and
-- groups it into a Model, using an action plus a toolbar button.
local Selection = game:GetService("Selection")
local History = game:GetService("ChangeHistoryService")

local toolbar = plugin:CreateToolbar("Organise")
local button = toolbar:CreateButton("Rename", "Number and group the selection", "", "Rename")
local action = plugin:CreatePluginAction("BatchRename", "Number and group", "Names the selection Item1, Item2, ...")

local function run()
	local items = Selection:Get()
	if #items == 0 then
		warn("BatchRename: nothing selected")
		return
	end
	local model = Instance.new("Model")
	model.Name = "Group"
	model.Parent = workspace
	for i, obj in ipairs(items) do
		obj.Name = "Item" .. i
		obj.Parent = model
	end
	Selection:Set({ model })
	History:SetWaypoint("Batch rename")
	print("renamed " .. #items)
end

button.Click:Connect(run)
action.Triggered:Connect(run)
