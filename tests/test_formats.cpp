// Tests for engine/formats: the XML reader and writer, the native .gbpx /
// .gbmx format, and Roblox XML import. Plain asserts, like the other tests.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../engine/formats/base64.hpp"
#include "../engine/formats/files.hpp"
#include "../engine/formats/format_error.hpp"
#include "../engine/formats/native_xml.hpp"
#include "../engine/formats/roblox_xml.hpp"
#include "../engine/formats/xml.hpp"

using namespace goblocks;
using namespace goblocks::formats;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

template <class F>
static std::string format_error(F&& f) {
    try { f(); } catch (const FormatError& e) { return e.message; }
    return "";
}

static bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

static Instance* find(Instance* root, const std::string& name) {
    if (root->name() == name) return root;
    for (const auto& c : root->children())
        if (Instance* f = find(c.get(), name)) return f;
    return nullptr;
}

static const RawProperty* raw(const Instance* inst, const std::string& name) {
    if (!inst || !inst->preserved()) return nullptr;
    for (const auto& r : inst->preserved()->properties)
        if (r.name == name) return &r;
    return nullptr;
}

static void test_xml() {
    XmlNode root = parse_xml(
        "\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!DOCTYPE x>\n<!-- c -->\n"
        "<a k=\"1 &amp; 2\" q='&quot;'>\r\n  <b>x &lt; y &#65;&#x42;</b>\n  <c><![CDATA[<raw> & ]]></c>\n"
        "  <d>line1\r\nline2&#13;</d><e/>\n</a>");
    CHECK(root.name == "a");
    CHECK(*root.attribute("k") == "1 & 2");
    CHECK(*root.attribute("q") == "\"");
    CHECK(root.children.size() == 4);
    CHECK(root.child("b")->text == "x < y AB");
    CHECK(root.child("c")->text == "<raw> & ");
    CHECK(root.child("d")->text == "line1\nline2\r");  // CRLF normalised, &#13; kept
    CHECK(root.child("e")->text.empty());
    CHECK(root.child("d")->line == 7);

    // The writer's output reads back the same.
    XmlNode again = parse_xml(write_xml(root));
    CHECK(again.child("d")->text == "line1\nline2\r");
    CHECK(*again.attribute("k") == "1 & 2");

    CHECK(contains(format_error([] { parse_xml("<a>\n<b></a>"); }), "line 2"));
    CHECK(!format_error([] { parse_xml("<a></a><b/>"); }).empty());
    CHECK(!format_error([] { parse_xml("<a>&bogus;</a>"); }).empty());
    CHECK(!format_error([] { parse_xml("<a"); }).empty());

    CHECK(xml_safe("plain\ttext\n"));
    CHECK(xml_safe("caf\xC3\xA9"));
    CHECK(!xml_safe(std::string("nul\0x", 5)));
    CHECK(!xml_safe("\xC3"));  // cut-off UTF-8
}

static void test_base64_and_ids() {
    for (const std::string& s : std::initializer_list<std::string>{"", "f", "fo", "foo", "foob", "fooba", "foobar", std::string("\0\xFF\x10", 3)})
        CHECK(base64_decode(base64_encode(s)) == s);
    CHECK(base64_encode("foobar") == "Zm9vYmFy");
    CHECK(base64_decode("Zm9v\nYmE=") == std::string("fooba"));
    CHECK(!base64_decode("Zm9v!"));

    InstanceId a = InstanceId::generate(), b = InstanceId::generate();
    CHECK(!(a == b));
    CHECK(InstanceId::parse(a.to_string()) == a);
    CHECK(a.to_string().size() == 32);
    CHECK(!InstanceId::parse("xyz"));
    CHECK(InstanceId::parse("0123456789ABCDEF0123456789abcdef")->to_string() == "0123456789abcdef0123456789abcdef");
}

// A small place that uses every kind of value the format writes.
static std::shared_ptr<Instance> sample_place() {
    auto game = Instance::create("DataModel", Access::Engine);
    game->set("Name", std::string("Obby"));
    auto ws = Instance::create("Workspace", Access::Engine);
    ws->set_parent(game.get());
    ws->set("Gravity", 98.1);
    auto model = Instance::create("Model");
    model->set("Name", std::string("Tower"));
    model->set_parent(ws.get());
    auto part = Instance::create("Part");
    part->set("Name", std::string("Base"));
    part->set_parent(model.get());
    part->set("Anchored", true);
    part->set("Transparency", 0.1);
    part->set("Size", Vector3{8.25f, 1, 1e-7f});
    part->set("Color", Color3{0.1f, 0.2f, 0.3f});
    part->set("Material", EnumValue{"Material", 288});
    part->set("Shape", EnumValue{"PartType", 0});
    CFrame cf;
    cf.pos = {1, 2, 3};
    cf.rot = {0, 0, 1, 0, 1, 0, -1, 0, 0};
    part->set("CFrame", cf);
    part->set("CustomPhysicalProperties", std::optional<PhysicalProperties>{PhysicalProperties{2, 0.5f, 0.25f, 1, 1}});
    part->set("CollisionGroup", std::string("odd \"<&>\"\r\nname\t"));
    part->set("RootPriority", int64_t{-7});
    model->set("PrimaryPart", InstanceRef{part.get()});
    part->set_attribute("Speed", 16.5);
    part->set_attribute("Label", std::string("hi"));
    part->set_attribute("Tint", Color3{1, 0.5f, 0});
    part->set_attribute("Kind", EnumValue{"Material", 512});
    part->set_attribute("Binary", std::string("\x01\x02 bytes", 8));

    auto script = Instance::create("Script");
    script->set_parent(part.get());
    script->set("Source", std::string("print(\"hi\")\nif a < b then\n\treturn\nend\n"));
    script->set("Enabled", false);

    auto temp = Instance::create("Folder");  // not saved: Archivable off
    temp->set("Name", std::string("Temp"));
    temp->set("Archivable", false);
    temp->set_parent(ws.get());
    Instance::create("Part")->set_parent(temp.get());

    auto value = Instance::create("ObjectValue");
    value->set("Name", std::string("Pointer"));
    value->set("Value", InstanceRef{temp.get()});  // points to something not saved
    value->set_parent(ws.get());

    auto lighting = Instance::create("Lighting", Access::Engine);
    lighting->set_parent(game.get());
    lighting->set("ClockTime", 6.5);
    return game;
}

static void test_native_round_trip() {
    auto game = sample_place();
    Instance* roots[] = {game.get()};
    std::vector<std::string> warnings;
    std::string text = write_native_xml(roots, FileKind::Place, &warnings);

    CHECK(contains(text, "<goblocks version=\"1\" kind=\"place\" features=\"attributes\">"));
    CHECK(contains(text, "<Enum name=\"Material\">Neon</Enum>"));
    CHECK(contains(text, "<Vector3 name=\"Size\">8.25 1 1e-07</Vector3>"));
    CHECK(!contains(text, "Temp"));
    CHECK(warnings.size() == 1 && contains(warnings[0], "Pointer.Value"));

    LoadResult loaded = read_native_xml(text);
    CHECK(loaded.kind == FileKind::Place);
    CHECK(loaded.warnings.empty());
    CHECK(loaded.roots.size() == 1);
    Instance* g = loaded.roots[0].get();
    CHECK(g->name() == "Obby" && g->id() == game->id());
    Instance* part = find(g, "Base");
    Instance* model = find(g, "Tower");
    CHECK(part && model);
    if (!part || !model) return;
    CHECK(part->id() == find(game.get(), "Base")->id());
    CHECK(std::get<InstanceRef>(model->get("PrimaryPart")).get() == part);
    CHECK(std::get<bool>(part->get("Anchored")));
    auto size = std::get<Vector3>(part->get("Size"));
    CHECK(size.x == 8.25f && size.z == 1e-7f);
    CHECK(std::get<EnumValue>(part->get("Shape")).value == 0);
    auto cf = std::get<CFrame>(part->get("CFrame"));
    CHECK(cf.pos.y == 2 && cf.rot[2] == 1 && cf.rot[6] == -1);
    auto phys = std::get<std::optional<PhysicalProperties>>(part->get("CustomPhysicalProperties"));
    CHECK(phys && phys->density == 2 && phys->elasticity == 0.25f);
    CHECK(std::get<std::string>(part->get("CollisionGroup")) == "odd \"<&>\"\r\nname\t");
    CHECK(std::get<int64_t>(part->get("RootPriority")) == -7);
    CHECK(std::get<double>(part->get_attribute("Speed")) == 16.5);
    CHECK(std::get<EnumValue>(part->get_attribute("Kind")).value == 512);
    CHECK(std::get<std::string>(part->get_attribute("Binary")) == std::string("\x01\x02 bytes", 8));
    Instance* script = find(g, "Script");
    CHECK(script && std::get<std::string>(script->get("Source", Access::Engine)) == "print(\"hi\")\nif a < b then\n\treturn\nend\n");
    CHECK(script && !std::get<bool>(script->get("Enabled")));
    Instance* pointer = find(g, "Pointer");
    CHECK(pointer && std::get<InstanceRef>(pointer->get("Value")).get() == nullptr);
    CHECK(find(g, "Temp") == nullptr);

    // Saving what was opened gives the same bytes: files only change when
    // the place does, which keeps version control diffs small.
    Instance* again[] = {g};
    std::string resaved = write_native_xml(again, FileKind::Place);
    CHECK(resaved == text);
    if (resaved != text) std::fprintf(stderr, "--- first save\n%s--- second save\n%s", text.c_str(), resaved.c_str());
}

static void test_native_refusals_and_unknowns() {
    CHECK(contains(format_error([] { read_native_xml("<goblocks version=\"2\" kind=\"model\"/>"); }), "newer GoBlocks"));
    CHECK(contains(format_error([] { read_native_xml("<goblocks version=\"1\" kind=\"model\" features=\"attributes holograms\"/>"); }),
                   "\"holograms\""));
    CHECK(!format_error([] { read_native_xml("<goblocks version=\"1\" kind=\"place\"/>"); }).empty());
    CHECK(!format_error([] { read_native_xml("<roblox version=\"4\"/>"); }).empty());

    // A file from a future GoBlocks with a class and a property this build
    // lacks: both are kept and written back unchanged.
    const char* future =
        "<goblocks version=\"1\" kind=\"model\">\n"
        "  <Item class=\"Part\" id=\"00000000000000000000000000000abc\">\n"
        "    <Properties>\n"
        "      <string name=\"Name\">P</string>\n"
        "      <Hologram name=\"Glow\">1 2 3</Hologram>\n"
        "      <bool name=\"Anchored\">maybe</bool>\n"
        "    </Properties>\n"
        "    <Item class=\"Teleporter\" id=\"00000000000000000000000000000abd\">\n"
        "      <Properties>\n"
        "        <Ref name=\"Target\">00000000000000000000000000000abc</Ref>\n"
        "      </Properties>\n"
        "    </Item>\n"
        "    <Item class=\"Folder\" id=\"00000000000000000000000000000abd\"/>\n"
        "  </Item>\n"
        "</goblocks>\n";
    LoadResult r = read_native_xml(future);
    CHECK(r.roots.size() == 1);
    Instance* p = r.roots[0].get();
    CHECK(raw(p, "Glow") && raw(p, "Anchored"));  // unknown type, unreadable value
    CHECK(p->children().size() == 2);
    Instance* tele = p->children()[0].get();
    CHECK(tele->class_name() == "UnsupportedInstance" && tele->preserved()->original_class == "Teleporter");
    CHECK(r.warnings.size() == 1 && contains(r.warnings[0], "same ID"));  // the duplicate Folder ID

    Instance* roots[] = {p};
    std::string out = write_native_xml(roots, FileKind::Model);
    CHECK(contains(out, "<Hologram name=\"Glow\">1 2 3</Hologram>"));
    CHECK(contains(out, "<bool name=\"Anchored\">maybe</bool>"));
    CHECK(contains(out, "<Item class=\"Teleporter\" id=\"00000000000000000000000000000abd\">"));
    CHECK(contains(out, "<Ref name=\"Target\">00000000000000000000000000000abc</Ref>"));
}

static void test_roblox_import() {
    std::ifstream in(std::string(GOBLOCKS_TEST_DATA) + "/roblox/sample.rbxlx", std::ios::binary);
    std::stringstream buf;
    buf << in.rdbuf();
    LoadResult r = import_roblox_xml(buf.str(), FileKind::Place);
    CHECK(r.kind == FileKind::Place && r.roots.size() == 1);
    Instance* game = r.roots[0].get();
    CHECK(game->is_a("DataModel"));
    CHECK(game->children().size() == 3);  // Workspace, Lighting, MarketplaceService stand-in

    Instance* ws = game->find_first_child("Workspace");
    CHECK(ws && ws->id().to_string() == "00000000000000000000000000000001");
    Instance* base = find(game, "Base");
    Instance* tower = find(game, "Tower");
    CHECK(base && tower);
    if (!base || !tower || !ws) return;
    CHECK(std::get<InstanceRef>(ws->get("CurrentCamera", Access::Engine)).get() == nullptr);  // nosave: kept raw
    CHECK(raw(ws, "CurrentCamera"));
    CHECK(std::get<InstanceRef>(tower->get("PrimaryPart")).get() == base);
    CHECK(std::get<CFrame>(tower->get("WorldPivot")).pos.z == 3);
    CHECK(std::get<bool>(base->get("Anchored")));
    CHECK(std::get<Vector3>(base->get("Size")).x == 8);
    auto color = std::get<Color3>(base->get("Color"));
    CHECK(color.r == 0 && color.g == 128 / 255.f && color.b == 1);
    CHECK(std::get<EnumValue>(base->get("Shape")).value == 2);
    CHECK(std::get<EnumValue>(base->get("Material")).value == 288);
    CHECK(std::get<CFrame>(base->get("CFrame")).pos.y == 5.5f);
    auto phys = std::get<std::optional<PhysicalProperties>>(base->get("CustomPhysicalProperties"));
    CHECK(phys && phys->elasticity_weight == 3);
    CHECK(std::get<double>(base->get_attribute("Speed")) == 16.5);
    CHECK(std::get<std::string>(base->get_attribute("Label")) == "hi there");
    CHECK(std::get<Color3>(base->get_attribute("Tint")).g == 0.5f);
    CHECK(!raw(base, "AttributesSerialize"));
    CHECK(raw(base, "Tags") && raw(base, "TopSurfaceInput"));

    Instance* decal = base->find_first_child("Decal");
    CHECK(decal && std::get<std::string>(decal->get("Texture")) == "textures/brick.png");
    CHECK(decal && std::get<EnumValue>(decal->get("Face")).value == 1);

    Instance* odd = find(game, "Odd");
    CHECK(odd && raw(odd, "Material") && raw(odd, "AttributesSerialize"));
    CHECK(odd && std::get<EnumValue>(odd->get("Material")).value == 256);  // default

    Instance* statue = find(game, "Statue");
    CHECK(statue && statue->class_name() == "UnsupportedInstance");
    CHECK(statue && statue->preserved()->original_class == "MeshPart");
    const RawProperty* shared = raw(statue, "PhysicalConfigData");
    CHECK(shared && contains(shared->data, "bWVzaCBieXRlcyAAAQ==") && contains(shared->data, "inline=\"true\""));

    Instance* spin = find(game, "Spin");
    CHECK(spin && !std::get<bool>(spin->get("Enabled")));
    CHECK(spin && contains(std::get<std::string>(spin->get("Source", Access::Engine)), "print(\"spin & <go>\")"));
    CHECK(spin && raw(spin, "Target"));

    Instance* lighting = game->find_first_child("Lighting");
    CHECK(lighting && std::get<double>(lighting->get("ClockTime")) == 6.5);
    CHECK(lighting && std::get<Color3>(lighting->get("Ambient")).g == 0.25f);

    CHECK(r.import_report);
    if (!r.import_report) return;
    const ImportReport& rep = *r.import_report;
    CHECK(rep.instance_count == 10);
    CHECK(rep.unsupported_classes.at("MeshPart") == 1);
    CHECK(rep.online_classes.at("MarketplaceService") == 1);
    CHECK(rep.unsupported_properties.count("Part.TopSurfaceInput (token)"));
    CHECK(rep.unsupported_properties.count("Part.Tags (BinaryString)"));
    CHECK(rep.unsupported_properties.count("Script.Target (Ref)"));
    CHECK(rep.unreadable_values.count("Part.Material (token)"));
    std::string report_text = rep.to_text();
    CHECK(contains(report_text, "MeshPart") && contains(report_text, "x2") == false);

    // Saving natively keeps every kept value, and opening that file brings
    // the converted values back with the same IDs.
    std::vector<std::string> warnings;
    Instance* roots[] = {game};
    std::string native = write_native_xml(roots, FileKind::Place, &warnings);
    CHECK(contains(native, "features=\"attributes roblox-raw\""));
    CHECK(contains(native, "<Raw origin=\"roblox-xml\">"));
    CHECK(contains(native, "<BinaryString name=\"Tags\">SGVsbG8AV29ybGQ=</BinaryString>"));
    CHECK(contains(native, "<Item class=\"MeshPart\""));
    LoadResult back = read_native_xml(native);
    Instance* g2 = back.roots[0].get();
    CHECK(back.warnings.empty());
    Instance* base2 = find(g2, "Base");
    CHECK(base2 && base2->id() == base->id() && raw(base2, "Tags"));
    Instance* statue2 = find(g2, "Statue");
    CHECK(statue2 && statue2->preserved()->original_class == "MeshPart" && raw(statue2, "MeshContent"));
    CHECK(raw(find(g2, "Spin"), "Target"));
    Instance* roots2[] = {g2};
    CHECK(write_native_xml(roots2, FileKind::Place) == native);
}

// Review fixes: damaged kept values, very deep trees, out-of-range numbers.
static void test_damaged_and_extreme_input() {
    // Kept values that claim an XML origin but are not one element must
    // still load, and every later save must succeed.
    const char* bad_raws[] = {
        "<Raw origin=\"roblox-xml\"/>",
        "<Raw origin=\"roblox-xml\"><string name=\"A\">1</string><string name=\"B\">2</string></Raw>",
        "<Raw origin=\"goblocks-xml\">hello</Raw>",
        "<Raw origin=\"goblocks-xml-attribute\">zz</Raw>",
    };
    for (const char* bad : bad_raws) {
        std::string file = std::string("<goblocks version=\"1\" kind=\"model\" features=\"roblox-raw\">"
                                       "<Item class=\"Part\" id=\"000000000000000000000000000000aa\"><Properties>") +
                           bad + "</Properties></Item></goblocks>";
        LoadResult r = read_native_xml(file);
        CHECK(r.roots.size() == 1 && r.roots[0]->preserved() && r.roots[0]->preserved()->properties.size() == 1);
        CHECK(r.warnings.size() == 1);
        Instance* roots[] = {r.roots[0].get()};
        std::string saved;
        CHECK(format_error([&] { saved = write_native_xml(roots, FileKind::Model); }).empty());
        // And the saved file reopens and saves to the same bytes.
        LoadResult again = read_native_xml(saved);
        CHECK(again.warnings.empty());
        Instance* roots2[] = {again.roots[0].get()};
        CHECK(write_native_xml(roots2, FileKind::Model) == saved);
    }
    // A damaged value already on an instance falls back instead of throwing.
    auto part = Instance::create("Part");
    part->preserved_data().properties.push_back({"Broken", "Vector3", "goblocks-xml", "<not closed"});
    Instance* roots[] = {part.get()};
    std::vector<std::string> warnings;
    std::string saved = write_native_xml(roots, FileKind::Model, &warnings);
    CHECK(warnings.size() == 1 && contains(saved, "encoding=\"base64\""));

    // Deep trees: whatever saves must reopen; past the limit, saving refuses.
    auto chain = [](int depth) {
        auto top = Instance::create("Folder");
        Instance* at = top.get();
        for (int i = 1; i < depth; ++i) {
            auto f = Instance::create("Folder");
            f->set_parent(at);
            at = f.get();
        }
        return top;
    };
    auto deep = chain(kMaxTreeDepth);
    Instance* deep_roots[] = {deep.get()};
    std::string deep_text = write_native_xml(deep_roots, FileKind::Model);
    CHECK(format_error([&] { read_native_xml(deep_text); }).empty());
    // A deeper tree cannot be built (set_parent refuses), so the writer's own
    // check is a backstop; files that are deeper are refused on open.
    std::string rbx = "<roblox version=\"4\">";
    for (int i = 0; i < kMaxTreeDepth + 1; ++i) rbx += "<Item class=\"Folder\" referent=\"r" + std::to_string(i) + "\">";
    for (int i = 0; i < kMaxTreeDepth + 1; ++i) rbx += "</Item>";
    rbx += "</roblox>";
    CHECK(contains(format_error([&] { import_roblox_xml(rbx, FileKind::Model); }), "nested more than"));

    // Numbers that do not fit their type are kept raw, never cast blindly.
    const char* numbers =
        "<roblox version=\"4\"><Item class=\"Frame\" referent=\"a\"><Properties>"
        "<UDim2 name=\"Size\"><XS>0</XS><XO>1e30</XO><YS>0</YS><YO>nan</YO></UDim2>"
        "<UDim2 name=\"Position\"><XS>1e300</XS><XO>5</XO><YS>0</YS><YO>-3</YO></UDim2>"
        "</Properties></Item>"
        "<Item class=\"Part\" referent=\"b\"><Properties>"
        "<Vector3 name=\"size\"><X>1e300</X><Y>-1e300</Y><Z>nan</Z></Vector3>"
        "<BrickColor name=\"BrickColor\">99999999999</BrickColor>"
        "</Properties></Item></roblox>";
    LoadResult n = import_roblox_xml(numbers, FileKind::Model);
    CHECK(n.roots.size() == 2);
    if (n.roots.size() == 2) {
        CHECK(raw(n.roots[0].get(), "Size"));
        auto pos = std::get<UDim2>(n.roots[0]->get("Position"));
        CHECK(std::isinf(pos.x.scale) && pos.y.offset == -3);
        auto size = std::get<Vector3>(n.roots[1]->get("Size"));
        CHECK(std::isinf(size.x) && size.y < 0 && std::isnan(size.z));
    }
    CHECK(read_native_xml("<goblocks version=\"1\" kind=\"model\"><Item class=\"Frame\" id=\"000000000000000000000000000000ab\">"
                          "<Properties><UDim name=\"Size\">0 99999999999</UDim></Properties></Item></goblocks>")
              .roots.size() == 1);

    // Two Workspaces in a place: loads, with a warning.
    LoadResult dup = import_roblox_xml(
        "<roblox version=\"4\"><Item class=\"Workspace\" referent=\"a\"/><Item class=\"Workspace\" referent=\"b\"/></roblox>",
        FileKind::Place);
    CHECK(dup.warnings.size() == 1 && contains(dup.warnings[0], "more than one Workspace"));
}

static void test_files() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / ("goblocks-test-" + InstanceId::generate().to_string());
    fs::create_directories(dir);
    auto game = sample_place();
    Instance* roots[] = {game.get()};

    CHECK(contains(format_error([&] { save_file(dir / "x.rbxlx", roots); }), "does not save Roblox"));
    CHECK(contains(format_error([&] { save_file(dir / "x.gbp", roots); }), "not built yet"));
    CHECK(!format_error([&] { save_file(dir / "x.txt", roots); }).empty());
    CHECK(contains(format_error([&] { open_file(dir / "x.rbxl"); }), "not supported yet"));

    save_file(dir / "place.gbpx", roots);
    CHECK(!fs::exists(dir / "place.gbpx.saving"));
    LoadResult r = open_file(dir / "place.gbpx");
    CHECK(r.kind == FileKind::Place && find(r.roots[0].get(), "Base"));

    // A model file holds loose instances.
    Instance* model[] = {find(game.get(), "Tower")};
    save_file(dir / "tower.GBMX", model);
    LoadResult m = open_file(dir / "tower.GBMX");
    CHECK(m.kind == FileKind::Model && m.roots.size() == 1 && m.roots[0]->name() == "Tower");

    LoadResult imported = open_file(std::string(GOBLOCKS_TEST_DATA) + "/roblox/sample.rbxlx");
    CHECK(imported.import_report && imported.import_report->unsupported_classes.size() == 1);
    fs::remove_all(dir);
}

int main() {
    try {
        test_xml();
        test_base64_and_ids();
        test_native_round_trip();
        test_native_refusals_and_unknowns();
        test_roblox_import();
        test_damaged_and_extreme_input();
        test_files();
    } catch (const FormatError& e) {
        std::fprintf(stderr, "FAIL: unexpected FormatError: %s\n", e.message.c_str());
        ++failures;
    } catch (const PropertyError& e) {
        std::fprintf(stderr, "FAIL: unexpected PropertyError: %s\n", e.message.c_str());
        ++failures;
    }
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    else std::puts("formats: all checks passed");
    return failures ? 1 : 0;
}
