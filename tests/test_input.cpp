// Tests for engine/input: UserInputService, ContextActionService and
// InputObject (docs/design/0015-player-input.md). Input is reported through
// the host, as the editor does, and checked from Luau.
#include <cstdio>
#include <string>
#include <vector>

#include "../engine/input/input.hpp"
#include "../engine/script/script_vm.hpp"

using namespace goblocks;
using namespace goblocks::input;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

// Enum.KeyCode numbers used below.
constexpr int32_t kW = 119, kE = 101, kSpace = 32, kButtonA = 1002, kThumbstick1 = 1016;

static std::vector<std::string> errors;
static script::ScriptVM* the_vm = nullptr;

// Runs Luau and reports any error it printed.
static bool run(const char* source) {
    size_t before = errors.size();
    bool ok = the_vm->run_source(source);
    for (size_t i = before; i < errors.size(); ++i) std::fprintf(stderr, "  luau: %s\n", errors[i].c_str());
    return ok && errors.size() == before;
}

int main() {
    auto game = Instance::create("DataModel", Access::Engine);
    script::ScriptVM vm(game, [](script::OutputKind kind, std::string_view text) {
        if (kind == script::OutputKind::Error) errors.emplace_back(text);
    });
    the_vm = &vm;
    std::shared_ptr<InputHost> host = InputHost::install(vm);

    // The services exist and look like services.
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        assert(uis == game:FindService("UserInputService"))
        assert(uis.KeyboardEnabled and uis.MouseEnabled and not uis.GamepadEnabled and not uis.TouchEnabled)
        assert(game:GetService("ContextActionService"))
        _G.log = {}
        local function note(kind)
            return function(input, processed)
                table.insert(_G.log, {kind, input.UserInputType.Name, input.KeyCode.Name,
                    input.UserInputState.Name, processed, input.Position, input.Delta, input})
            end
        end
        uis.InputBegan:Connect(note("began"))
        uis.InputChanged:Connect(note("changed"))
        uis.InputEnded:Connect(note("ended"))
    )"));

    // Keys: Begin and End on one reused InputObject; repeats are ignored.
    host->key(kW, true);
    host->key(kW, true);
    CHECK(host->key_down(kW));
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        assert(#_G.log == 1, #_G.log)
        local e = _G.log[1]
        assert(e[1] == "began" and e[2] == "Keyboard" and e[3] == "W" and e[4] == "Begin" and e[5] == false)
        assert(uis:IsKeyDown(Enum.KeyCode.W) and not uis:IsKeyDown(Enum.KeyCode.S))
        local held = uis:GetKeysPressed()
        assert(#held == 1 and held[1].KeyCode == Enum.KeyCode.W and held[1] == e[8])
    )"));
    host->key(kW, false);
    CHECK(!host->key_down(kW));
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        local e = _G.log[2]
        assert(e[1] == "ended" and e[3] == "W" and e[4] == "End" and e[8] == _G.log[1][8])
        assert(not uis:IsKeyDown(Enum.KeyCode.W) and #uis:GetKeysPressed() == 0)
        _G.log = {}
    )"));

    // Mouse: movement with deltas, buttons, the wheel.
    host->mouse_move(100, 50);  // first position: no delta, no event
    host->mouse_move(110, 45);
    host->mouse_button(1, true, 110, 45);
    host->wheel(110, 45, -1);
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        assert(#_G.log == 3, #_G.log)
        local m = _G.log[1]
        assert(m[1] == "changed" and m[2] == "MouseMovement" and m[4] == "Change")
        assert(m[6] == Vector3.new(110, 45, 0) and m[7] == Vector3.new(10, -5, 0))
        assert(_G.log[2][1] == "began" and _G.log[2][2] == "MouseButton1")
        assert(_G.log[3][2] == "MouseWheel" and _G.log[3][6].Z == -1)
        assert(uis:GetMouseLocation() == Vector2.new(110, 45))
        assert(uis:IsMouseButtonPressed(Enum.UserInputType.MouseButton1))
        assert(not uis:IsMouseButtonPressed(Enum.UserInputType.MouseButton2))
        local b = uis:GetMouseButtonsPressed()
        assert(#b == 1 and b[1] == Enum.UserInputType.MouseButton1)
        _G.log = {}
    )"));
    host->mouse_button(1, false, 110, 45);
    CHECK(!host->mouse_down(1));

    // Gamepads: connect, buttons, sticks, state, disconnect.
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        _G.pads = {}
        uis.GamepadConnected:Connect(function(pad) table.insert(_G.pads, "+" .. pad.Name) end)
        uis.GamepadDisconnected:Connect(function(pad) table.insert(_G.pads, "-" .. pad.Name) end)
        _G.log = {}
    )"));
    host->gamepad_connected(0, true);
    host->gamepad_button(0, kButtonA, true);
    host->gamepad_axis(0, kThumbstick1, 0.5f, -1, 0);
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        assert(_G.pads[1] == "+Gamepad1" and uis.GamepadEnabled)
        assert(uis:GetGamepadConnected(Enum.UserInputType.Gamepad1))
        assert(not uis:GetGamepadConnected(Enum.UserInputType.Gamepad2))
        local pads = uis:GetConnectedGamepads()
        assert(#pads == 1 and pads[1] == Enum.UserInputType.Gamepad1)
        assert(uis:IsGamepadButtonDown(Enum.UserInputType.Gamepad1, Enum.KeyCode.ButtonA))
        assert(not uis:IsGamepadButtonDown(Enum.UserInputType.Gamepad1, Enum.KeyCode.ButtonB))
        assert(_G.log[1][2] == "Gamepad1" and _G.log[1][3] == "ButtonA" and _G.log[1][4] == "Begin")
        assert(_G.log[2][3] == "Thumbstick1" and _G.log[2][6] == Vector3.new(0.5, -1, 0))
        assert(#uis:GetGamepadState(Enum.UserInputType.Gamepad1) == 2)
        _G.log = {}
    )"));
    host->gamepad_connected(0, false);  // ends ButtonA first
    CHECK(!host->gamepad_button_down(0, kButtonA));
    CHECK(run(R"(
        local uis = game:GetService("UserInputService")
        assert(_G.log[1][1] == "ended" and _G.log[1][3] == "ButtonA")
        assert(_G.pads[2] == "-Gamepad1" and not uis.GamepadEnabled)
        _G.log = {}
    )"));

    // ContextActionService: priority, latest bind first, Pass and Sink,
    // gameProcessedEvent, info, Cancel on unbind.
    CHECK(run(R"(
        local cas = game:GetService("ContextActionService")
        _G.calls = {}
        local function act(result)
            return function(name, state, input)
                table.insert(_G.calls, name .. ":" .. state.Name .. ":" .. input.KeyCode.Name)
                return result
            end
        end
        cas:BindAction("low", act(nil), false, Enum.KeyCode.E)
        cas:BindActionAtPriority("high", act(Enum.ContextActionResult.Pass), false,
            Enum.ContextActionPriority.High.Value, Enum.KeyCode.E)
        cas:BindAction("later", act(Enum.ContextActionResult.Pass), false, Enum.KeyCode.E, Enum.UserInputType.Gamepad1)
        local info = cas:GetBoundActionInfo("high")
        assert(info.priorityLevel == 3000 and info.inputTypes[1] == Enum.KeyCode.E)
        local all = cas:GetAllBoundActionInfo()
        assert(all.low and all.high and all.later and all.later.stackOrder == 3)
        assert(next(cas:GetBoundActionInfo("missing")) == nil)
        assert(cas:GetButton("low") == nil)
        assert(not pcall(function() cas:BindAction("bad", act(nil), false, "E") end))
    )"));
    host->key(kE, true);
    CHECK(run(R"(
        local c = _G.calls
        assert(#c == 3, #c)
        assert(c[1] == "high:Begin:E" and c[2] == "later:Begin:E" and c[3] == "low:Begin:E", table.concat(c, ","))
        assert(_G.log[1][1] == "began" and _G.log[1][5] == true)
        _G.calls = {}
        local cas = game:GetService("ContextActionService")
        cas:UnbindAction("low")  -- E is held: low gets Cancel
        assert(#_G.calls == 1 and _G.calls[1] == "low:Cancel:E", table.concat(_G.calls, ","))
        _G.calls = {}
        _G.log = {}
    )"));
    host->key(kE, false);
    CHECK(run(R"(
        -- Everything left passes, so the input is not processed.
        assert(#_G.calls == 2 and _G.log[1][5] == false)
        local cas = game:GetService("ContextActionService")
        cas:UnbindAllActions()
        assert(next(cas:GetAllBoundActionInfo()) == nil)
        _G.calls = {}
        _G.log = {}
    )"));

    // An action bound by a script that has stopped is skipped.
    auto script = Instance::create("Script", Access::Engine);
    script->set("Source", std::string(R"(
        game:GetService("ContextActionService"):BindAction("gone", function()
            table.insert(_G.calls, "gone")
        end, false, Enum.KeyCode.Space)
    )"), Access::Engine);
    script->set_parent(game.get());
    CHECK(vm.run_script(script));
    vm.stop_script(script.get());
    host->key(kSpace, true);
    CHECK(run("assert(#_G.calls == 0, #_G.calls) assert(_G.log[1][5] == false)"));

    // release_all ends what is held.
    host->key(kW, true);
    host->mouse_button(2, true, 0, 0);
    host->release_all();
    CHECK(!host->key_down(kW) && !host->key_down(kSpace) && !host->mouse_down(2) && host->keys().empty());

    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::printf("input: all checks passed\n");
    return failures ? 1 : 0;
}
