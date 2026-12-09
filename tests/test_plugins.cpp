// Tests for the plugin layer (engine/plugins): Selection, the per-plugin
// ChangeHistoryService, plugin settings and their JSON, and the host's
// loading, unloading and reloading with a fake script runner.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "../engine/plugins/plugin_host.hpp"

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

static std::shared_ptr<Instance> make(const char* cls, Instance* parent = nullptr, const char* name = nullptr) {
    auto i = Instance::create(cls, Access::Engine);
    if (name) i->set("Name", std::string(name), Access::Engine);
    if (parent) i->set_parent(parent);
    return i;
}

using List = std::vector<std::shared_ptr<Instance>>;

// ---------------------------------------------------------------- Selection

static void test_selection() {
    auto game = make("DataModel");
    auto a = make("Part", game.get(), "A"), b = make("Part", game.get(), "B"), c = make("Part", game.get(), "C");
    auto outside = make("Part", nullptr, "Outside");
    Selection sel(game);
    int fired = 0;
    sel.selection_changed().connect([&] { ++fired; });

    sel.set(List{b, a, b, outside});  // duplicates and outsiders dropped
    CHECK((sel.get() == List{b, a}) && fired == 1);
    sel.set(List{a, b});  // same set, other order: no event
    CHECK(fired == 1);
    sel.add(List{a, c});  // only c is new
    CHECK((sel.get() == List{a, b, c}) && fired == 2);  // Set took the new order
    sel.add(List{a});
    CHECK(fired == 2);
    sel.remove(List{outside});
    CHECK(fired == 2);
    sel.remove(List{a});
    CHECK((sel.get() == List{b, c}) && fired == 3);

    // Deleting a selected instance hides it at once; prune() reports it.
    c->set_parent(nullptr);
    CHECK((sel.get() == List{b}) && fired == 3);
    sel.prune();
    CHECK(fired == 4);
    sel.prune();
    CHECK(fired == 4);

    // Moving it back does not reselect it.
    c->set_parent(game.get());
    CHECK((sel.get() == List{b}));

    sel.toggle(c);
    CHECK(sel.contains(*c) && fired == 5);
    sel.toggle(c);
    CHECK(!sel.contains(*c) && fired == 6);
    sel.set_one(a);
    CHECK((sel.get() == List{a}) && fired == 7);
    sel.clear();
    CHECK(sel.empty() && fired == 8);
    sel.clear();
    CHECK(fired == 8);

    // Selection never keeps an instance alive.
    auto temp = make("Part", game.get(), "Temp");
    sel.set_one(temp);
    std::weak_ptr<Instance> w = temp;
    temp->set_parent(nullptr);
    temp.reset();
    CHECK(w.expired() && sel.empty());

    // Selecting everything in a big place stays fast (add was quadratic).
    List many;
    for (int i = 0; i < 20000; ++i) many.push_back(make("Part", game.get()));
    auto t0 = std::chrono::steady_clock::now();
    sel.add(many);
    sel.add(many);
    sel.set(many);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(sel.get().size() == 20000);
    CHECK(ms < 2000);
}

// ---------------------------------------------------------------- ChangeHistoryService

static void test_change_history() {
    auto game = make("DataModel");
    auto ws = make("Workspace", game.get());
    History history(game);
    ChangeHistoryService a(&history, "A.lua"), b(&history, "B.lua");

    auto part = make("Part", ws.get(), "P");
    a.set_waypoint("Insert");
    CHECK(a.get_can_undo() == std::optional<std::string>("Insert"));
    CHECK(b.get_can_undo() == a.get_can_undo());  // one shared undo list

    // One recording per plugin, and only the owner may finish it.
    auto ra = a.try_begin_recording("Move");
    CHECK(ra && !a.try_begin_recording("Again"));
    auto rb = b.try_begin_recording("Paint");
    CHECK(rb);
    CHECK(!b.finish_recording(*ra, FinishRecording::Commit));
    CHECK(a.is_recording_in_progress() && a.is_recording_in_progress(*ra) && !a.is_recording_in_progress(*rb));
    CHECK(b.finish_recording(*rb, FinishRecording::Commit));

    // A plugin that unloads with a recording open has it cancelled, so its
    // change is reverted and undo works again.
    part->set("Anchored", true);
    CHECK(!a.undo());  // blocked by the open recording
    CHECK(a.cancel_open_recordings() == 1);
    CHECK(std::get<bool>(part->get("Anchored")) == false);
    CHECK(!history.is_recording());
    CHECK(a.undo());

    // With no place attached everything is a quiet no-op.
    ChangeHistoryService none(nullptr, "C.lua");
    none.set_waypoint("x");
    CHECK(!none.undo() && !none.get_can_undo() && !none.try_begin_recording("r"));

    // Switching places cancels recordings left in the old one.
    auto rc = a.try_begin_recording("Late");
    CHECK(rc);
    a.attach(nullptr);
    CHECK(!history.is_recording());
}

// ---------------------------------------------------------------- settings

static void test_settings_json() {
    SettingTable t;
    t["name"] = SettingValue("Align \"tool\"\n\xC3\xA9");
    t["count"] = SettingValue(3);
    t["ratio"] = SettingValue(0.1);
    t["on"] = SettingValue(true);
    t["list"] = SettingValue(SettingArray{SettingValue(1), SettingValue("two"), SettingValue()});
    t["nested"] = SettingValue(SettingTable{{"x", SettingValue(-2.5e-3)}});
    SettingValue v(t);
    std::string text = to_json(v);
    CHECK(from_json(text) == v);
    CHECK(from_json(" { \"a\" : [ ] , \"b\" : {} } ") ==
          SettingValue(SettingTable{{"a", SettingValue(SettingArray{})}, {"b", SettingValue(SettingTable{})}}));
    CHECK(from_json("\"\\u00e9\\ud83d\\ude00\"") == SettingValue("\xC3\xA9\xF0\x9F\x98\x80"));
    // A lone surrogate becomes U+FFFD instead of invalid UTF-8.
    CHECK(from_json("\"\\ud800\"") == SettingValue("\xEF\xBF\xBD"));
    CHECK(from_json("\"\\udc00x\"") == SettingValue("\xEF\xBF\xBDx"));

    for (const char* bad : {"", "{", "[1,]", "{\"a\" 1}", "tru", "\"open", "1 2", "{1:2}"}) {
        bool threw = false;
        try {
            from_json(bad);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        CHECK(threw);
    }
    std::string deep(100, '[');
    bool threw = false;
    try {
        from_json(deep);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

// ---------------------------------------------------------------- host

static void write_file(const fs::path& p, const std::string& text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
}

// Stands in for the Luau runtime: "runs" a plugin by reading commands from
// the script's Source, one per line.
struct FakeRunner : PluginRunner {
    std::vector<std::string> log;
    void start(Plugin& plugin, const std::shared_ptr<Instance>& root) override {
        std::string src = std::get<std::string>(root->get("Source", Access::Engine));
        log.push_back("start " + plugin.id());
        if (src.find("error") != std::string::npos) {
            plugin.create_toolbar("Half made");
            throw std::runtime_error("syntax error near 'error'");
        }
        if (src.find("toolbar") != std::string::npos) {
            auto& tb = plugin.create_toolbar("Tools");
            auto& btn = tb.create_button("go", "Do it", "", "Go");
            btn.click().connect([this, &plugin] { log.push_back("click " + plugin.id()); });
        }
        if (src.find("property") != std::string::npos)
            plugin.unloading().connect([] { throw PropertyError{"bad property in Unloading"}; });
        if (src.find("deact") != std::string::npos) {
            plugin.deactivation().connect([] { throw std::runtime_error("Deactivation handler failed"); });
            plugin.activate(false);
        }
        if (src.find("startprop") != std::string::npos) throw PropertyError{"Part has no property Foo"};
        if (src.find("record") != std::string::npos) plugin.change_history().try_begin_recording("Left open");
        plugin.unloading().connect([this, &plugin] { log.push_back("unloading " + plugin.id()); });
    }
    void stop(Plugin& plugin) override {
        log.push_back("stop " + plugin.id());
        if (plugin.id() == "E.lua") throw 42;  // not even an exception class
    }
};

static void test_host() {
    fs::path root = fs::temp_directory_path() / ("goblocks-plugins-" + std::to_string(std::rand()));
    fs::path dir = root / "plugins", state = root / "state";
    fs::create_directories(dir);
    write_file(dir / "A.lua", "toolbar");
    write_file(dir / "B.luau", "error");
    write_file(dir / ".hidden.lua", "toolbar");
    write_file(dir / "notes.txt", "not a plugin");
    write_file(dir / "C.rbxmx", "<roblox/>");

    auto game = make("DataModel");
    History history(game);
    Selection selection(game);

    PluginHost host(dir, state);
    std::vector<std::string> out;
    host.output().connect([&](const std::string& s, PluginHost::MessageKind) { out.push_back(s); });
    host.attach_place(game, &history, &selection);

    // Without a runtime, plugins are found but not started.
    host.load_all();
    CHECK(host.plugins().size() == 2);  // A.lua, B.luau; .rbxmx has no reader yet
    CHECK(host.find("A.lua") && host.find("A.lua")->state == PluginHost::State::Unloaded);

    FakeRunner runner;
    host.set_runner(&runner);
    host.set_model_loader(".rbxmx", [](const fs::path&) -> std::shared_ptr<Instance> {
        auto s = Instance::create("Script", Access::Engine);
        s->set("Source", std::string("toolbar"), Access::Engine);
        return s;
    });
    host.load_all();
    CHECK(host.plugins().size() == 3);
    auto* a = host.find("A.lua");
    auto* b = host.find("B.luau");
    auto* c = host.find("C.rbxmx");
    CHECK(a && a->state == PluginHost::State::Running && a->plugin);
    CHECK(c && c->state == PluginHost::State::Running);
    // A failing plugin is marked failed and leaves nothing behind.
    CHECK(b && b->state == PluginHost::State::Failed && !b->plugin && b->error.find("syntax") != std::string::npos);

    // The shell presses the button; the plugin hears Click.
    auto& btn = *a->plugin->toolbars().at(0)->buttons().at(0);
    CHECK(btn.text() == "Go" && btn.tooltip() == "Do it");
    btn.press();
    btn.set_enabled(false);
    btn.press();  // disabled: no click
    CHECK(std::count(runner.log.begin(), runner.log.end(), "click A.lua") == 1);

    // Duplicate ids are refused.
    bool threw = false;
    try {
        a->plugin->toolbars()[0]->create_button("go", "", "");
    } catch (const PluginError&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(&a->plugin->create_toolbar("Tools") == a->plugin->toolbars()[0].get());
    auto& act = a->plugin->create_plugin_action("Align", "Align parts", "Lines parts up");
    CHECK(act.full_id() == "A.lua/Align");
    int triggered = 0;
    act.triggered().connect([&] { ++triggered; });
    act.trigger();
    CHECK(triggered == 1);

    // Activate: one plugin at a time; the previous one hears Deactivation.
    int a_deactivated = 0;
    a->plugin->deactivation().connect([&] { ++a_deactivated; });
    a->plugin->activate(true);
    CHECK(a->plugin->is_activated() && host.active_plugin() == a->plugin.get());
    c->plugin->activate(false);
    CHECK(!a->plugin->is_activated() && a_deactivated == 1);
    c->plugin->deactivate();
    CHECK(!host.active_plugin());

    // Tool activation: the editor hears who is active, and mouse events
    // reach only the active plugin, taken exclusively with Activate(true).
    std::vector<Plugin*> active_log;
    Connection active_conn = host.active_changed().connect([&](Plugin* p) { active_log.push_back(p); });
    int a_moves = 0, c_moves = 0, a_clicks = 0;
    a->plugin->mouse().move().connect([&] { ++a_moves; });
    c->plugin->mouse().move().connect([&] { ++c_moves; });
    a->plugin->mouse().button1_down().connect([&] {
        ++a_clicks;
        CHECK(a->plugin->mouse().state().x == 40);  // state is stored before the event fires
    });
    MouseState ms;
    ms.x = 40;
    CHECK(!host.mouse_event(MouseEvent::Move, ms));  // nobody active
    CHECK(!host.active_mouse());
    a->plugin->activate(true);
    CHECK((active_log == std::vector<Plugin*>{a->plugin.get()}));
    CHECK(host.active_mouse() == &a->plugin->mouse());
    CHECK(host.mouse_event(MouseEvent::Move, ms));  // exclusive: the editor ignores it
    CHECK(host.mouse_event(MouseEvent::Button1Down, ms));
    CHECK(a_moves == 1 && c_moves == 0 && a_clicks == 1);
    c->plugin->activate(false);
    CHECK(!host.mouse_event(MouseEvent::Move, ms));  // shared with the editor's tools
    CHECK(a_moves == 1 && c_moves == 1);
    std::vector<std::string> keys;
    c->plugin->mouse().key_down().connect([&](const std::string& k) { keys.push_back(k); });
    CHECK(!host.key_event(true, "e") && keys == std::vector<std::string>{"e"});
    // The user picks an editor tool: the plugin is deactivated.
    host.deactivate_active();
    CHECK(!host.active_plugin() && active_log.back() == nullptr);
    active_conn.disconnect();

    // Settings survive a reload.
    a->plugin->set_setting("size", SettingValue(12));
    CHECK(host.reload("A.lua"));
    a = host.find("A.lua");
    CHECK(a->plugin->get_setting("size") == SettingValue(12));
    CHECK(fs::exists(state / "settings" / "A.lua.json"));
    CHECK(std::find(runner.log.begin(), runner.log.end(), "unloading A.lua") != runner.log.end());

    // A plugin that unloads mid-recording gets it cancelled, with a warning.
    write_file(dir / "D.lua", "record");
    host.rescan();
    auto* d = host.find("D.lua");
    CHECK(d && d->state == PluginHost::State::Running && history.is_recording());
    host.set_enabled("D.lua", false);
    CHECK(d->state == PluginHost::State::Disabled && !history.is_recording());
    CHECK(std::any_of(out.begin(), out.end(), [](const std::string& s) { return s.find("cancelled") != std::string::npos; }));

    // Disabled plugins stay disabled in the next session.
    {
        PluginHost again(dir, state);
        again.set_runner(&runner);
        again.load_all();
        CHECK(again.find("D.lua")->state == PluginHost::State::Disabled);
        CHECK(again.find("A.lua")->state == PluginHost::State::Running);
    }
    host.set_enabled("D.lua", true);
    CHECK(host.find("D.lua")->state == PluginHost::State::Running);
    host.set_enabled("D.lua", false);

    // A failed plugin is not retried until its file changes.
    std::size_t starts = std::count(runner.log.begin(), runner.log.end(), "start B.luau");
    host.rescan();
    CHECK(std::count(runner.log.begin(), runner.log.end(), "start B.luau") == (long)starts);
    // File times can be coarse; make sure the new one differs.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    write_file(dir / "B.luau", "toolbar");
    fs::last_write_time(dir / "B.luau", fs::last_write_time(dir / "B.luau") + std::chrono::seconds(2));
    host.rescan();
    CHECK(host.find("B.luau")->state == PluginHost::State::Running);

    // Errors that are not std::exception, and throwing Unloading or
    // Deactivation handlers, never escape the host.
    write_file(dir / "E.lua", "property deact");
    write_file(dir / "F.lua", "startprop");
    host.rescan();
    CHECK(host.find("E.lua")->state == PluginHost::State::Running && host.find("E.lua")->plugin->is_activated());
    CHECK(host.find("F.lua")->state == PluginHost::State::Failed && host.find("F.lua")->error == "Part has no property Foo");
    CHECK(host.reload("E.lua"));
    CHECK(std::any_of(out.begin(), out.end(), [](const std::string& s) { return s.find("bad property in Unloading") != std::string::npos; }));
    CHECK(std::any_of(out.begin(), out.end(), [](const std::string& s) { return s.find("Deactivation handler failed") != std::string::npos; }));
    CHECK(std::any_of(out.begin(), out.end(), [](const std::string& s) { return s.find("unknown error") != std::string::npos; }));

    // A setting too deep to read back is refused, and the file stays good.
    {
        SettingValue deep(1);
        for (int i = 0; i < 70; ++i) deep = SettingValue(SettingArray{deep});
        auto& p = *host.find("A.lua")->plugin;
        bool refused = false;
        try {
            p.set_setting("deep", deep);
        } catch (const PluginError&) {
            refused = true;
        }
        CHECK(refused && p.get_setting("deep").is_nil());
        PluginSettings reread(state / "settings" / "A.lua.json");
        CHECK(reread.load_error().empty() && reread.get("size") == SettingValue(12));
    }

    // Removed files are unloaded and forgotten.
    fs::remove(dir / "C.rbxmx");
    host.rescan();
    CHECK(!host.find("C.rbxmx"));

    // Detaching the place restarts running plugins with no history.
    std::size_t a_starts = std::count(runner.log.begin(), runner.log.end(), "start A.lua");
    host.attach_place(nullptr, nullptr, nullptr);
    CHECK(std::count(runner.log.begin(), runner.log.end(), "start A.lua") == (long)a_starts + 1);
    CHECK(!host.find("A.lua")->plugin->change_history().get_can_undo());

    host.unload_all();
    CHECK(!host.find("A.lua")->plugin);
    host.set_runner(nullptr);
    std::error_code ec;
    fs::remove_all(root, ec);
}

int main() {
    test_selection();
    test_change_history();
    test_settings_json();
    test_host();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("plugin tests passed");
    return 0;
}
