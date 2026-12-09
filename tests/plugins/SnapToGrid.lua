-- Compatibility plugin 1: a toolbar button that snaps the selected parts'
-- positions to a grid, as one undo step. Written for GoBlocks' test suite;
-- it only uses the documented plugin API.
local Selection = game:GetService("Selection")
local History = game:GetService("ChangeHistoryService")

local GRID = 4
local toolbar = plugin:CreateToolbar("Layout Helpers")
local button = toolbar:CreateButton("SnapToGrid", "Snap selected parts to a grid", "", "Snap")
button.ClickableWhenViewportHidden = true

local function snap(n)
	return math.floor(n / GRID + 0.5) * GRID
end

local function run()
	local recording = History:TryBeginRecording("Snap to grid")
	local count = 0
	for _, obj in ipairs(Selection:Get()) do
		if obj:IsA("BasePart") then
			local p = obj.Position
			obj.Position = Vector3.new(snap(p.X), snap(p.Y), snap(p.Z))
			count += 1
		end
	end
	if recording then
		History:FinishRecording(recording, Enum.FinishRecordingOperation.Commit)
	end
	print(("snapped %d parts"):format(count))
end

button.Click:Connect(run)
