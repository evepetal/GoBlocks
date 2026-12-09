// goblocks: the GoBlocks entry point. With no arguments it opens the editor;
// the flags report what the engine's API database contains.
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string_view>
#include <vector>

#include "engine/core/instance.hpp"
#include "engine/formats/files.hpp"
#include "engine/formats/format_error.hpp"
#ifdef GOBLOCKS_HAS_EDITOR
#include "editor/editor_main.hpp"
#endif

#ifndef GOBLOCKS_VERSION
#define GOBLOCKS_VERSION "0.0.0-dev"
#endif

using namespace goblocks;

static void usage() {
    std::puts("Usage: goblocks [FILE | --help | --version | --classes | --class NAME | --globals | --self-test | --editor-test]\n"
              "       goblocks --check FILE           open a place or model and report what it holds\n"
              "       goblocks --convert FILE OUTPUT  open any supported file, save it as .gbp, .gbm, .gbpx or .gbmx");
}

static int list_classes() {
    for (const auto& c : Reflection::get().classes()) {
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
    for (const auto& g : Reflection::get().globals())
        std::printf("%-22s %-10s %s\n", g.name, kinds[static_cast<int>(g.kind)],
                    g.engine_provided ? "GoBlocks" : "Luau");
    return 0;
}

// Creates one of every creatable class; used by the Flatpak build as a smoke test.
static int self_test() {
    int n = 0;
    for (const auto& c : Reflection::get().classes()) {
        if (c.flags & api::Abstract) continue;
        auto inst = Instance::create(c.name, Access::Engine);
        if (!inst) return 1;
        ++n;
    }
    std::printf("GoBlocks %s: %d classes OK\n", GOBLOCKS_VERSION, n);
    return 0;
}

static int count_instances(const Instance& inst) {
    int n = 1;
    for (const auto& c : inst.children()) n += count_instances(*c);
    return n;
}

static void print_load(const formats::LoadResult& r) {
    int n = 0;
    for (const auto& root : r.roots) n += count_instances(*root);
    std::printf("%s with %d instance%s\n", r.kind == formats::FileKind::Place ? "Place" : "Model", n, n == 1 ? "" : "s");
    for (const auto& w : r.warnings) std::printf("warning: %s\n", w.c_str());
    if (r.import_report) std::fputs(r.import_report->to_text().c_str(), stdout);
}

// --check and --convert: the file formats without the editor, for scripts
// and for checking a Roblox file before opening it.
static int check_file(const char* path) {
    print_load(formats::open_file(path));
    return 0;
}

static int convert_file(const char* in, const char* out) {
    formats::LoadResult r = formats::open_file(in);
    print_load(r);
    std::vector<Instance*> roots;
    for (const auto& root : r.roots) roots.push_back(root.get());
    std::vector<std::string> warnings;
    formats::save_file(out, roots, &warnings);
    for (const auto& w : warnings) std::printf("warning: %s\n", w.c_str());
    std::printf("Saved %s\n", out);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
#ifdef GOBLOCKS_HAS_EDITOR
        return goblocks::editor::run_editor();
#else
        usage();
        return 0;
#endif
    }
    std::string_view a = argv[1];
#ifdef GOBLOCKS_HAS_EDITOR
    // `goblocks place.gbpx` opens a file in the editor (the desktop file
    // passes files this way).
    if (!a.starts_with("-")) return goblocks::editor::run_editor(argv[1]);
#endif
    try {
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::printf("GoBlocks %s\n", GOBLOCKS_VERSION); return 0; }
        if (a == "--classes") return list_classes();
        if (a == "--class" && argc > 2) return show_class(argv[2]);
        if (a == "--globals") return list_globals();
        if (a == "--self-test") return self_test();
        if (a == "--check" && argc > 2) return check_file(argv[2]);
        if (a == "--convert" && argc > 3) return convert_file(argv[2], argv[3]);
#ifdef GOBLOCKS_HAS_EDITOR
        if (a == "--editor-test") return goblocks::editor::run_editor_self_test();
#endif
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "error: %s\n", e.message.c_str());
        return 1;
    } catch (const PropertyError& e) {
        std::fprintf(stderr, "error: %s\n", e.message.c_str());
        return 1;
    }
    usage();
    return 2;
}
