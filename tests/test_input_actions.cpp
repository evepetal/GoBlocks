// Tests for the Input Action System: InputContext, InputAction and
// InputBinding (docs/design/0017-input-action-system.md). Input is reported
// through the host, as the editor does, and checked from Luau.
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
constexpr int32_t kW = 119, kA = 97, kS = 115, kD = 100, kE = 101, kLeftShift = 304, kThumbstick1 = 1016,
                  kButtonR2 = 1006;

static std::vector<std::string> errors;
static script::ScriptVM* the_vm = nullptr;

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

    // A Bool action on E and a Direction2D action on WASD and the left stick.
    CHECK(run(R"(
        local ctx = Instance.new("InputContext")
        assert(ctx.Enabled and ctx.Priority == 1000 and not ctx.Sink)
        local use = Instance.new("InputAction")
        assert(use.Type == Enum.InputActionType.Bool and use:GetState() == false)
        use.Name = "Use"
        use.Parent = ctx
        local b = Instance.new("InputBinding")
        assert(b.PressedThreshold == 0.5 and b.ClampMagnitudeToOne and b.Vector2Scale == Vector2.new(1, 1))
        b.KeyCode = Enum.KeyCode.E
        b.Parent = use
        local move = Instance.new("InputAction")
        move.Name = "Move"
        move.Type = Enum.InputActionType.Direction2D
        assert(move:GetState() == Vector2.zero)
        move.Parent = ctx
        local keys = Instance.new("InputBinding")
        keys.Up, keys.Down, keys.Left, keys.Right = Enum.KeyCode.W, Enum.KeyCode.S, Enum.KeyCode.A, Enum.KeyCode.D
        keys.Parent = move
        local stick = Instance.new("InputBinding")
        stick.KeyCode = Enum.KeyCode.Thumbstick1
        stick.Parent = move
        ctx.Parent = game
        _G.log = {}
        use.Pressed:Connect(function() table.insert(_G.log, "pressed") end)
        use.Released:Connect(function() table.insert(_G.log, "released") end)
        use.StateChanged:Connect(function(v) table.insert(_G.log, v) end)
        _G.ctx, _G.use, _G.move, _G.keys, _G.stick = ctx, use, move, keys, stick
    )"));

    // Pressed, StateChanged and Released for a key.
    host->key(kE, true);
    CHECK(run(R"(assert(_G.use:GetState() == true) assert(_G.log[1] == "pressed" and _G.log[2] == true, #_G.log)
        assert(_G.use.PreferredBinding == _G.use:FindFirstChildOfClass("InputBinding")))"));
    host->key(kE, false);
    CHECK(run(R"(assert(_G.use:GetState() == false) assert(_G.log[3] == "released" and _G.log[4] == false))"));

    // Direction keys: W and D make (1, 1), clamped to length 1.
    host->key(kW, true);
    host->key(kD, true);
    CHECK(run(R"(local v = _G.move:GetState() assert(math.abs(v.Magnitude - 1) < 1e-4 and v.X > 0 and v.Y > 0, tostring(v)))"));
    host->key(kW, false);
    host->key(kD, false);
    CHECK(run("assert(_G.move:GetState() == Vector2.zero)"));

    // The stick: inside the dead zone reads zero, a full push reads full.
    host->gamepad_connected(0, true);
    host->gamepad_axis(0, kThumbstick1, 0.05f, 0, 0);
    CHECK(run("assert(_G.move:GetState() == Vector2.zero)"));
    host->gamepad_axis(0, kThumbstick1, 0, 1, 0);
    CHECK(run(R"(local v = _G.move:GetState() assert(math.abs(v.Y - 1) < 1e-4 and v.X == 0, tostring(v)))"));
    // The latest binding to act wins: A while the stick is held.
    host->key(kA, true);
    CHECK(run(R"(assert(_G.move:GetState() == Vector2.new(-1, 0), tostring(_G.move:GetState())))"));
    host->key(kA, false);
    CHECK(run(R"(local v = _G.move:GetState() assert(math.abs(v.Y - 1) < 1e-4, tostring(v)))"));
    host->gamepad_axis(0, kThumbstick1, 0, 0, 0);

    // A trigger on a Bool action: press at 0.5, release only below 0.2.
    CHECK(run(R"(
        local trig = Instance.new("InputBinding")
        trig.KeyCode = Enum.KeyCode.ButtonR2
        trig.Parent = _G.use
        _G.log = {}
    )"));
    host->gamepad_axis(0, kButtonR2, 0, 0, 0.3f);
    CHECK(run("assert(_G.use:GetState() == false)"));
    host->gamepad_axis(0, kButtonR2, 0, 0, 0.7f);
    CHECK(run("assert(_G.use:GetState() == true)"));
    host->gamepad_axis(0, kButtonR2, 0, 0, 0.3f);
    CHECK(run("assert(_G.use:GetState() == true)"));
    host->gamepad_axis(0, kButtonR2, 0, 0, 0.1f);
    CHECK(run(R"(assert(_G.use:GetState() == false) assert(#_G.log == 4, #_G.log))"));

    // Modifiers: Shift+E only.
    CHECK(run("_G.use:FindFirstChildOfClass('InputBinding').PrimaryModifier = Enum.KeyCode.LeftShift"));
    host->key(kE, true);
    CHECK(run("assert(_G.use:GetState() == false)"));
    host->key(kE, false);
    host->key(kLeftShift, true);
    host->key(kE, true);
    CHECK(run("assert(_G.use:GetState() == true)"));
    host->key(kE, false);
    host->key(kLeftShift, false);
    CHECK(run("_G.use:FindFirstChildOfClass('InputBinding').PrimaryModifier = Enum.KeyCode.None"));

    // A disabled action or context reads its default.
    CHECK(run("_G.ctx.Enabled = false"));
    host->key(kE, true);
    CHECK(run("assert(_G.use:GetState() == false)"));
    host->key(kE, false);
    CHECK(run("_G.ctx.Enabled = true"));

    // A higher-priority context that sinks takes E from the lower one;
    // without Sink both see it.
    CHECK(run(R"(
        local menu = Instance.new("InputContext")
        menu.Priority = 2000
        menu.Sink = true
        local close = Instance.new("InputAction")
        close.Parent = menu
        local b = Instance.new("InputBinding")
        b.KeyCode = Enum.KeyCode.E
        b.Parent = close
        menu.Parent = game
        _G.menu, _G.close = menu, close
    )"));
    host->key(kE, true);
    CHECK(run("assert(_G.close:GetState() == true and _G.use:GetState() == false)"));
    host->key(kE, false);
    CHECK(run("_G.menu.Sink = false"));
    host->key(kE, true);
    CHECK(run("assert(_G.close:GetState() == true and _G.use:GetState() == true)"));
    host->key(kE, false);
    CHECK(run("_G.menu:Destroy()"));

    // Fire: a Scriptable binding is driven only by scripts; values must fit the Type.
    CHECK(run(R"(
        local b = Instance.new("InputBinding")
        b.Type = Enum.InputBindingType.Scriptable
        b.KeyCode = Enum.KeyCode.S
        b.Parent = _G.move
        b:Fire(Vector2.new(0.5, 0))
        assert(_G.move:GetState() == Vector2.new(0.5, 0))
        b:Fire(Vector2.zero)
        assert(_G.move:GetState() == Vector2.zero)
        assert(not pcall(function() b:Fire(true) end))
        _G.use:Fire(true)
        assert(_G.use:GetState() == true)
        _G.use:Fire(false)
        assert(_G.use:GetState() == false)
        b:Recalibrate()
    )"));
    host->key(kS, true);
    CHECK(run("assert(_G.move:GetState() == Vector2.new(0, -1))"));  // the key binding, not the scriptable one
    host->key(kS, false);

    // Direction1D with Scale, and ViewportPosition from the pointer.
    CHECK(run(R"(
        local zoom = Instance.new("InputAction")
        zoom.Type = Enum.InputActionType.Direction1D
        local b = Instance.new("InputBinding")
        b.Up, b.Down, b.Scale = Enum.KeyCode.W, Enum.KeyCode.S, 2
        b.Parent = zoom
        zoom.Parent = _G.ctx
        local point = Instance.new("InputAction")
        point.Type = Enum.InputActionType.ViewportPosition
        local p = Instance.new("InputBinding")
        p.KeyCode = Enum.KeyCode.MousePosition
        p.Parent = point
        point.Parent = _G.ctx
        _G.zoom, _G.point = zoom, point
    )"));
    host->key(kS, true);
    host->mouse_move(10, 20);
    host->mouse_move(30, 40);
    CHECK(run("assert(_G.zoom:GetState() == -2) assert(_G.point:GetState() == Vector2.new(30, 40))"));
    host->release_all();
    CHECK(run("assert(_G.zoom:GetState() == 0 and _G.move:GetState() == Vector2.zero)"));

    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::printf("input_actions: all checks passed\n");
    return failures ? 1 : 0;
}
