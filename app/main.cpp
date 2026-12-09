// goblocks: the GoBlocks entry point. With no arguments it opens the editor;
// the flags report what the engine's API database contains.
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string_view>

#include "engine/core/instance.hpp"
#ifdef GOBLOCKS_HAS_EDITOR
#include "editor/editor.hpp"
#endif

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0-dev"
#endif

using namespace goblocks;

static void usage() {
    std::puts("Usage: goblocks [--help | --version | --classes | --class NAME | --globals | --self-test]");
}

static int list_classes() {
    for (const auto& c : api::kClasses) {
        const char* kind = (c.flags & api::Abstract) ? " (abstract)"
                         : (c.flags & api::Service)  ? " (service)" : "";
        std::printf("%s%s\n", c.name, kind);
    }
    return 0;
}

static int show_class(std::string_view name) {
    const Reflection& r = Reflection::get();
    const api::ClassInfo* c = r.find_class(name);
    if (!c) {
        std::fprintf(stderr, "%.*s: %s\n", int(name.size()), name.data(),
                     r.is_excluded(name) ? "not available in GoBlocks (offline engine)" : "unknown class");
        return 1;
    }
    std::printf("%s", c->name);
    for (const api::ClassInfo* p = r.parent_of(*c); p; p = r.parent_of(*p)) std::printf(" : %s", p->name);
    std::puts("");
    for (const api::PropInfo* p : r.properties(*c)) {
        std::printf("  [%s] %s%s%s%s\n", p->category, p->name,
                    p->default_text ? " = " : "", p->default_text ? p->default_text : "",
                    (p->flags & api::ReadOnly) ? "  (read-only)" : "");
    }
    return 0;
}

static int list_globals() {
    static const char* kinds[] = {"function", "value", "library", "data type"};
    for (const auto& g : api::kGlobals)
        std::printf("%-22s %-10s %s\n", g.name, kinds[static_cast<int>(g.kind)],
                    g.engine_provided ? "GoBlocks" : "Luau");
    return 0;
}

// Creates one of every creatable class; used by the Flatpak build as a smoke test.
static int self_test() {
    int n = 0;
    for (const auto& c : api::kClasses) {
        if (c.flags & api::Abstract) continue;
        auto inst = Instance::create(c.name, Access::Engine);
        if (!inst) return 1;
        ++n;
    }
    std::printf("GoBlocks %s: %d classes OK\n", GOBLOCKS_VERSION, n);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
#ifdef GOBLOCKS_HAS_EDITOR
        return goblocks::editor::Editor().run();
#else
        usage();
        return 0;
#endif
    }
    std::string_view a = argv[1];
    try {
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::printf("GoBlocks %s\n", GOBLOCKS_VERSION); return 0; }
        if (a == "--classes") return list_classes();
        if (a == "--class" && argc > 2) return show_class(argv[2]);
        if (a == "--globals") return list_globals();
        if (a == "--self-test") return self_test();
    } catch (const PropertyError& e) {
        std::fprintf(stderr, "error: %s\n", e.message.c_str());
        return 1;
    }
    usage();
    return 2;
}
