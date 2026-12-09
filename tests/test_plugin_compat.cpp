// Plugin compatibility suite: toolbar plugins written the way Studio plugins
// usually are (tests/plugins/*.lua) must load without errors and do their
// job through the real PluginHost and Luau runner. When a plugin calls an API
// GoBlocks lacks, its load fails and the message names the missing member,
// which is how the suite reports gaps.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "../engine/plugins/luau/luau_runner.hpp"

using namespace goblocks;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static std::vector<std::string> lines;
static bool log_has(const std::string& s) {
    for (const auto& l : lines)
        if (l.find(s) != std::string::npos) return true;
    return false;
}

static Vector3 position_of(const std::shared_ptr<Instance>& p) {
    return std::get<Vector3>(p->get("Position", Access::Engine));
}

static bool near(Vector3 v, float x, float y, float z) {
    return std::abs(v.x - x) < 1e-4f && std::abs(v.y - y) < 1e-4f && std::abs(v.z - z) < 1e-4f;
}

int main() {
    fs::path root = fs::temp_directory_path() / ("goblocks-plugin-compat-" + std::to_string(std::rand()));
    fs::create_directories(root / "plugins");
    // Copy the suite's plugins so the host's reload and settings files stay
    // out of the source tree.
    for (const auto& e : fs::directory_iterator(GOBLOCKS_COMPAT_PLUGINS_DIR))
        fs::copy_file(e.path(), root / "plugins" / e.path().filename());

    LuauPluginRunner runner([](script::OutputKind, std::string_view s) { lines.emplace_back(s); });
    auto game = Instance::create("DataModel", Access::Engine);
    auto workspace = Instance::create("Workspace", Access::Engine);
    workspace->set_parent(game.get());
    History history(game);
    Selection selection(game);

    {
        PluginHost host(root / "plugins", root / "state");
        host.set_runner(&runner);
        host.attach_place(game, &history, &selection);
        host.load_all();

        for (const char* name : {"SnapToGrid.lua", "BatchRename.lua", "PaintTool.lua"}) {
            auto* p = host.find(name);
            CHECK(p && p->state == PluginHost::State::Running);
            if (!p || p->state != PluginHost::State::Running) {
                std::fprintf(stderr, "plugin %s did not load\n", name);
                for (const auto& l : lines) std::fprintf(stderr, "  | %s\n", l.c_str());
                return 1;
            }
        }

        auto make_part = [&](const char* name, Vector3 pos) {
            auto part = Instance::create("Part", Access::Engine);
            part->set("Name", std::string(name), Access::Engine);
            part->set("Position", pos, Access::Engine);
            history.set_enabled(false);
            part->set_parent(workspace.get());
            history.set_enabled(true);
            return part;
        };
        auto a = make_part("A", Vector3{5.1f, 1.9f, -2.2f});
        auto b = make_part("B", Vector3{9.9f, 0.4f, 3.0f});

        // Plugin 1: snap the selection to a 4-stud grid, one undo step.
        { std::vector<std::shared_ptr<Instance>> v{a, b}; selection.set(v); }
        host.find("SnapToGrid.lua")->plugin->toolbars().at(0)->buttons().at(0)->press();
        CHECK(log_has("snapped 2 parts"));
        CHECK(near(position_of(a), 4, 0, -4));
        CHECK(near(position_of(b), 8, 0, 4));
        CHECK(history.can_undo() == std::optional<std::string>("Snap to grid"));
        CHECK(history.undo());
        CHECK(position_of(a).x > 5.0f);

        // Plugin 2: number and group, by button and by action.
        { std::vector<std::shared_ptr<Instance>> v{a, b}; selection.set(v); }
        host.find("BatchRename.lua")->plugin->toolbars().at(0)->buttons().at(0)->press();
        CHECK(log_has("renamed 2"));
        auto* group = workspace->find_first_child("Group");
        CHECK(group && group->find_first_child("Item1") && group->find_first_child("Item2"));

        // Plugin 3: the paint tool takes the mouse once its button is pressed.
        auto* paint = host.find("PaintTool.lua");
        paint->plugin->toolbars().at(0)->buttons().at(0)->press();
        CHECK(paint->plugin->is_activated());
        MouseState ms;
        ms.target = a;
        CHECK(host.mouse_event(MouseEvent::Button1Down, ms));
        CHECK(log_has("painted Item1"));
        host.deactivate_active();
        CHECK(!paint->plugin->is_activated());
        CHECK(!host.mouse_event(MouseEvent::Button1Down, ms));

        host.unload_all();
        host.set_runner(nullptr);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        for (const auto& l : lines) std::fprintf(stderr, "  | %s\n", l.c_str());
        return 1;
    }
    std::puts("plugin compatibility suite passed");
    return 0;
}
