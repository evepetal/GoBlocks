// Checks the editor's settings store: defaults, limits, the file on disk.
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "check.hpp"
#include "editor/settings/settings.hpp"

using goblocks::editor::Settings;

static std::filesystem::path scratch(const char* name) {
    return std::filesystem::temp_directory_path() / (std::string("goblocks_settings_") + name);
}

static void test_defaults_and_limits() {
    Settings s;
    CHECK(s.number("camera.speed") == 32);
    CHECK(s.boolean("view.grid"));
    CHECK(s.number("no.such.setting") == 0);  // a typo reads as zero, never crashes
    s.set("camera.speed", 1000);              // above the maximum
    CHECK(s.number("camera.speed") == 256);
    s.set("camera.fov", 5);                   // below the minimum
    CHECK(s.number("camera.fov") == 20);
    s.set("view.grid", 7);                    // any non-zero is on
    CHECK(s.boolean("view.grid") && s.number("view.grid") == 1);
    s.set("path.plugins", 3);                 // read-only rows ignore writes
    CHECK(s.number("path.plugins") == 0);
}

static void test_reset_and_changes() {
    Settings s;
    const unsigned start = s.changes();
    s.set("camera.speed", 64);
    CHECK(!s.is_default("camera.speed") && s.changes() == start + 1);
    s.set("camera.speed", 64);  // same value: not a change
    CHECK(s.changes() == start + 1);
    s.set("camera.speed", 32);  // back to the default counts as default
    CHECK(s.is_default("camera.speed"));
    s.set("view.grid", 0);
    s.set("camera.fov", 90);
    s.reset("view.grid");
    CHECK(s.boolean("view.grid") && s.number("camera.fov") == 90);
    s.reset_all();
    CHECK(s.number("camera.fov") == 70 && s.is_default("camera.fov"));
}

static void test_save_and_load() {
    const auto file = scratch("roundtrip.ini");
    Settings a;
    a.set("camera.speed", 100);
    a.set("view.grid", 0);
    CHECK(a.save(file));
    Settings b;
    CHECK(b.load(file));
    CHECK(b.number("camera.speed") == 100 && !b.boolean("view.grid"));
    CHECK(b.changes() == 0);  // what was just read is not a pending change
    std::filesystem::remove(file);

    Settings c;
    CHECK(!c.load(scratch("missing.ini")));  // first run: no file, defaults stay
    CHECK(c.number("camera.speed") == 32);
}

static void test_bad_file() {
    const auto file = scratch("bad.ini");
    {
        std::ofstream out(file);
        out << "# comment\ncamera.speed=abc\ncamera.fov=999\nunknown.key=5\nnoequals\nview.grid=0\ncamera.look=nan\n";
    }
    Settings s;
    CHECK(s.load(file));
    CHECK(s.number("camera.speed") == 32);  // unreadable value: default
    CHECK(s.number("camera.fov") == 120);   // out of range: clamped
    CHECK(!s.boolean("view.grid"));         // the good line still applies
    CHECK(s.number("camera.look") == 1);    // nan ignored
    std::filesystem::remove(file);
}

static void test_search() {
    Settings s;
    const auto* speed = s.find("camera.speed");
    CHECK(speed != nullptr);
    CHECK(Settings::matches(*speed, ""));
    CHECK(Settings::matches(*speed, "SPEED"));      // case does not matter
    CHECK(Settings::matches(*speed, "camera"));     // category
    CHECK(Settings::matches(*speed, "editor"));     // page
    CHECK(!Settings::matches(*speed, "shadows"));
}

int main() {
    test_defaults_and_limits();
    test_reset_and_changes();
    test_save_and_load();
    test_bad_file();
    test_search();
    if (failures) std::printf("%d checks failed\n", failures);
    else std::printf("settings: all checks passed\n");
    return failures ? 1 : 0;
}
