// Tests for engine/formats: the XML reader and writer, the native .gbpx /
// .gbmx format, and Roblox XML import. Plain asserts, like the other tests.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../engine/formats/base64.hpp"
#include "../engine/formats/files.hpp"
#include "../engine/formats/format_error.hpp"
#include "../engine/formats/native_binary.hpp"
#include "../engine/formats/operations.hpp"
#include "../engine/formats/roblox_binary.hpp"
#include "../engine/formats/binary_io.hpp"
#include "../engine/formats/compression.hpp"
#include "../engine/formats/native_xml.hpp"
#include "../engine/formats/roblox_xml.hpp"
#include "../engine/formats/xml.hpp"
#include "../engine/modeling/solid_modeling.hpp"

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
    CHECK(!raw(base, "Tags") && raw(base, "TopSurfaceInput"));
    // The tags blob ("Hello\0World") becomes real tags.
    CHECK(base->tags() == std::vector<std::string>({"Hello", "World"}));

    Instance* decal = base->find_first_child("Decal");
    CHECK(decal && std::get<std::string>(decal->get("Texture")) == "textures/brick.png");
    CHECK(decal && std::get<EnumValue>(decal->get("Face")).value == 1);

    Instance* odd = find(game, "Odd");
    CHECK(odd && raw(odd, "Material") && raw(odd, "AttributesSerialize"));
    CHECK(odd && std::get<EnumValue>(odd->get("Material")).value == 256);  // default

    Instance* statue = find(game, "Statue");
    CHECK(statue && statue->class_name() == "UnsupportedInstance");
    CHECK(statue && statue->preserved()->original_class == "NotYetSupportedPart");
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
    CHECK(rep.unsupported_classes.at("NotYetSupportedPart") == 1);
    CHECK(rep.online_classes.at("MarketplaceService") == 1);
    CHECK(rep.unsupported_properties.count("Part.TopSurfaceInput (token)"));
    CHECK(!rep.unsupported_properties.count("Part.Tags (BinaryString)"));
    CHECK(rep.unsupported_properties.count("Script.Target (Ref)"));
    CHECK(rep.unreadable_values.count("Part.Material (token)"));
    std::string report_text = rep.to_text();
    CHECK(contains(report_text, "NotYetSupportedPart") && contains(report_text, "x2") == false);

    // Saving natively keeps every kept value, and opening that file brings
    // the converted values back with the same IDs.
    std::vector<std::string> warnings;
    Instance* roots[] = {game};
    std::string native = write_native_xml(roots, FileKind::Place, &warnings);
    CHECK(contains(native, "features=\"attributes roblox-raw\""));
    CHECK(contains(native, "<Raw origin=\"roblox-xml\">"));
    CHECK(contains(native, "<Item class=\"NotYetSupportedPart\""));
    LoadResult back = read_native_xml(native);
    Instance* g2 = back.roots[0].get();
    CHECK(back.warnings.empty());
    Instance* base2 = find(g2, "Base");
    CHECK(base2 && base2->id() == base->id() && base2->has_tag("World"));
    Instance* statue2 = find(g2, "Statue");
    CHECK(statue2 && statue2->preserved()->original_class == "NotYetSupportedPart" && raw(statue2, "MeshContent"));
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

// Old Snap and Glue joints arrive as Welds that keep their parts and offsets.
static void test_old_joints_become_welds() {
    const char* text =
        "<roblox version=\"4\">"
        "<Item class=\"Part\" referent=\"a\"/><Item class=\"Part\" referent=\"b\"/>"
        "<Item class=\"Snap\" referent=\"s\"><Properties><string name=\"Name\">Snap</string>"
        "<Ref name=\"Part0\">a</Ref><Ref name=\"Part1\">b</Ref>"
        "<CoordinateFrame name=\"C0\"><X>0</X><Y>1</Y><Z>0</Z><R00>1</R00><R01>0</R01><R02>0</R02>"
        "<R10>0</R10><R11>1</R11><R12>0</R12><R20>0</R20><R21>0</R21><R22>1</R22></CoordinateFrame>"
        "</Properties></Item>"
        "<Item class=\"Glue\" referent=\"g\"/></roblox>";
    LoadResult r = import_roblox_xml(text, FileKind::Model);
    CHECK(r.roots.size() == 4);
    if (r.roots.size() != 4) return;
    Instance& snap = *r.roots[2];
    CHECK(snap.class_name() == "Weld" && !snap.preserved());
    CHECK(std::get<std::string>(snap.get("Name")) == "Snap");
    CHECK(std::get<InstanceRef>(snap.get("Part0")).get() == r.roots[0].get());
    CHECK(std::get<InstanceRef>(snap.get("Part1")).get() == r.roots[1].get());
    CHECK(std::get<CFrame>(snap.get("C0")).pos.y == 1);
    CHECK(r.roots[3]->class_name() == "Weld");
    const ImportReport& rep = *r.import_report;
    CHECK(rep.unsupported_classes.empty());
    CHECK(rep.notes.size() == 2 && rep.notes[1] == "Turned 1 old Snap joint into Weld.");
}

static std::string xml_of(const LoadResult& r) {
    std::vector<Instance*> roots;
    for (const auto& root : r.roots) roots.push_back(root.get());
    return write_native_xml(roots, r.kind);
}

static std::string binary_of(const LoadResult& r, Codec codec = Codec::Zstd) {
    std::vector<Instance*> roots;
    for (const auto& root : r.roots) roots.push_back(root.get());
    return write_native_binary(roots, r.kind, nullptr, codec);
}

static void test_native_binary() {
    auto game = sample_place();
    Instance* roots[] = {game.get()};
    std::vector<std::string> warnings;
    std::string bin = write_native_binary(roots, FileKind::Place, &warnings);
    CHECK(looks_like_native_binary(bin));
    CHECK(warnings.size() == 1 && contains(warnings[0], "Pointer.Value"));

    LoadResult loaded = read_native_binary(bin);
    CHECK(loaded.kind == FileKind::Place && loaded.warnings.empty());
    Instance* g = loaded.roots[0].get();
    Instance* part = find(g, "Base");
    Instance* model = find(g, "Tower");
    CHECK(part && model && g->id() == game->id());
    if (!part || !model) return;
    CHECK(std::get<InstanceRef>(model->get("PrimaryPart")).get() == part);
    CHECK(std::get<Vector3>(part->get("Size")).z == 1e-7f);
    CHECK(std::get<EnumValue>(part->get_attribute("Kind")).value == 512);
    CHECK(std::get<std::string>(part->get_attribute("Binary")) == std::string("\x01\x02 bytes", 8));
    CHECK(find(g, "Temp") == nullptr);

    // Lossless both ways: XML -> binary -> XML gives the same text, and
    // binary -> XML -> binary gives the same bytes, for every codec.
    std::string xml = write_native_xml(roots, FileKind::Place);
    CHECK(xml_of(loaded) == xml);
    CHECK(binary_of(read_native_xml(xml)) == bin);
    CHECK(binary_of(loaded) == bin);  // resaving changes nothing
    for (Codec c : {Codec::None, Codec::Lz4, Codec::Zstd}) {
        std::string coded = write_native_binary(roots, FileKind::Place, nullptr, c);
        CHECK(xml_of(read_native_binary(coded)) == xml);
    }

    // A model of loose instances.
    Instance* loose[] = {find(game.get(), "Tower"), find(game.get(), "Script")};
    LoadResult m = read_native_binary(write_native_binary(loose, FileKind::Model));
    CHECK(m.kind == FileKind::Model && m.roots.size() == 2 && m.roots[1]->name() == "Script");
}

// Unknown classes, properties and values survive any number of saves and
// reopens, in either form, and come back out where they started.
static void test_unknown_data_survives() {
    const char* future =
        "<goblocks version=\"1\" kind=\"model\">\n"
        "  <Item class=\"Part\" id=\"00000000000000000000000000000abc\">\n"
        "    <Properties>\n"
        "      <string name=\"Name\">P</string>\n"
        "      <Hologram name=\"Glow\">1 2 3</Hologram>\n"
        "      <bool name=\"Anchored\">maybe</bool>\n"
        "    </Properties>\n"
        "    <Attributes>\n"
        "      <Sparkle name=\"Fizz\">lots</Sparkle>\n"
        "    </Attributes>\n"
        "    <Item class=\"Teleporter\" id=\"00000000000000000000000000000abd\">\n"
        "      <Properties>\n"
        "        <Ref name=\"Target\">00000000000000000000000000000abc</Ref>\n"
        "        <float name=\"Range\">12.5</float>\n"
        "      </Properties>\n"
        "    </Item>\n"
        "  </Item>\n"
        "</goblocks>\n";
    std::string xml = xml_of(read_native_xml(future));
    LoadResult r = read_native_xml(xml);
    for (int round = 0; round < 3; ++round) {
        std::string bin = binary_of(r, round == 1 ? Codec::Lz4 : Codec::Zstd);
        LoadResult back = read_native_binary(bin);
        CHECK(back.warnings.empty());
        CHECK(xml_of(back) == xml);
        r = read_native_xml(xml_of(back));
    }
    Instance* p = r.roots[0].get();
    CHECK(raw(p, "Glow") && raw(p, "Anchored") && raw(p, "Fizz"));
    CHECK(p->children()[0]->preserved()->original_class == "Teleporter");

    // A value a newer binary file holds that this build cannot read: a
    // property record with an unknown type, and an attribute likewise.
    auto part = Instance::create("Part", Access::Engine);
    part->set("Name", std::string("Future"), Access::Engine);
    part->preserved_data().properties.push_back({"Glow", "Hologram", "goblocks-binary", std::string("\x00\x01\xff", 3)});
    part->preserved_data().properties.push_back({"Anchored", "bool", "goblocks-binary", std::string("\x07", 1)});
    part->preserved_data().properties.push_back({"Fizz", "Sparkle", "goblocks-binary-attribute", "abc"});
    Instance* one[] = {part.get()};
    std::string bin = write_native_binary(one, FileKind::Model);
    LoadResult back = read_native_binary(bin);
    Instance* q = back.roots[0].get();
    CHECK(q->name() == "Future" && !std::get<bool>(q->get("Anchored")));
    CHECK(raw(q, "Glow") && raw(q, "Glow")->data == std::string("\x00\x01\xff", 3));
    CHECK(raw(q, "Anchored") && raw(q, "Fizz") && raw(q, "Fizz")->origin == "goblocks-binary-attribute");
    // Through XML and back to binary: the same bytes.
    CHECK(binary_of(read_native_xml(xml_of(back))) == bin);
    CHECK(binary_of(back) == bin);
}

static void test_damaged_binary() {
    auto game = sample_place();
    Instance* roots[] = {game.get()};
    std::string bin = write_native_binary(roots, FileKind::Place, nullptr, Codec::None);

    // Header: 8 magic, u16 version, u8 kind, u8 codec, u32 reserved.
    std::string newer = bin;
    newer[8] = 2;
    CHECK(contains(format_error([&] { read_native_binary(newer); }), "newer GoBlocks"));

    // Any flipped byte in the instance data fails the checksum.
    std::string flipped = bin;
    flipped[flipped.size() / 2] ^= 0x20;
    CHECK(!format_error([&] { read_native_binary(flipped); }).empty());
    std::string zbin = write_native_binary(roots, FileKind::Place);
    for (size_t i = 16; i < zbin.size(); i += 7) {
        std::string damaged = zbin;
        damaged[i] ^= 0x5a;
        CHECK(!format_error([&] { read_native_binary(damaged); }).empty());
    }

    // Every cut-short file is refused, never read out of bounds.
    for (size_t n = 0; n < zbin.size(); n += 3)
        CHECK(!format_error([&] { read_native_binary(zbin.substr(0, n)); }).empty());

    // Chunk headers are 20 bytes: tag, codec, 3 zero, stored, raw, crc.
    auto chunk = [](std::string_view tag, std::string_view body) {
        std::string c(tag);
        c += std::string(4, '\0');
        auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) c += static_cast<char>(v >> (8 * i)); };
        u32(static_cast<uint32_t>(body.size()));
        u32(static_cast<uint32_t>(body.size()));
        u32(crc32(body));
        c += body;
        return c;
    };
    // An unknown optional chunk (lowercase tag) is skipped; an unknown
    // required one (uppercase) is refused.
    std::string with_optional = bin.substr(0, 16) + chunk("thmb", "picture") + bin.substr(16);
    CHECK(read_native_binary(with_optional).roots.size() == 1);
    std::string with_required = bin.substr(0, 16) + chunk("TERR", "voxels") + bin.substr(16);
    CHECK(contains(format_error([&] { read_native_binary(with_required); }), "\"TERR\""));
    std::string feat = std::string("\x01\0\0\0\x09\0\0\0holograms", 17);
    std::string with_feature = bin.substr(0, 16) + chunk("FEAT", feat) + bin.substr(16);
    CHECK(contains(format_error([&] { read_native_binary(with_feature); }), "\"holograms\""));
    CHECK(!format_error([] { read_native_binary("<goblocks version=\"1\" kind=\"model\"/>"); }).empty());

    // FEAT and TREE appear once each: a repeated TREE would add its
    // instances a second time.
    auto stored = [&](size_t at) {
        uint32_t n = 0;
        for (int i = 3; i >= 0; --i) n = (n << 8) | static_cast<uint8_t>(bin[at + 8 + static_cast<size_t>(i)]);
        return static_cast<size_t>(n);
    };
    size_t tree_at = 16 + 20 + stored(16);  // after the header and the FEAT chunk
    size_t tree_len = 20 + stored(tree_at);
    std::string twice = bin.substr(0, tree_at) + bin.substr(tree_at, tree_len) + bin.substr(tree_at);
    CHECK(contains(format_error([&] { read_native_binary(twice); }), "two TREE"));
    std::string two_feat = bin.substr(0, 16) + chunk("FEAT", std::string(4, '\0')) + bin.substr(16);
    CHECK(contains(format_error([&] { read_native_binary(two_feat); }), "two FEAT"));
}

// Builds Roblox binary files by hand, following the layout notes, so the
// importer is tested without shipping files made by Roblox Studio. (It was
// also checked against real Studio saves of both forms; see
// docs/file-format.md.)
class RobloxBinaryBuilder {
public:
    // A column of big-endian `width`-byte numbers, interleaved.
    static std::string interleave(const std::vector<uint64_t>& values, int width) {
        std::string out;
        for (int b = width - 1; b >= 0; --b)
            for (uint64_t v : values) out += static_cast<char>((v >> (8 * b)) & 0xFF);
        return out;
    }
    static uint64_t zigzag(int64_t v) { return (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63); }
    static std::string ints(const std::vector<int64_t>& v, int width = 4) {
        std::vector<uint64_t> z;
        for (int64_t x : v) z.push_back(zigzag(x) & (width == 4 ? 0xFFFFFFFFull : ~0ull));
        return interleave(z, width);
    }
    static std::string referents(const std::vector<int32_t>& refs) {
        std::vector<int64_t> deltas;
        int32_t last = 0;
        for (int32_t r : refs) { deltas.push_back(static_cast<int64_t>(r) - last); last = r; }
        return ints(deltas);
    }
    static std::string floats(const std::vector<float>& v) {
        std::vector<uint64_t> bits;
        for (float f : v) {
            uint32_t b;
            std::memcpy(&b, &f, 4);
            bits.push_back((b << 1) | (b >> 31));  // sign bit last
        }
        return interleave(bits, 4);
    }
    static std::string str(std::string_view s) {
        ByteWriter w;
        w.str(s);
        return std::move(w.data());
    }

    void inst(uint32_t class_id, std::string_view name, const std::vector<int32_t>& refs, Codec codec = Codec::None) {
        ByteWriter w;
        w.u32(class_id);
        w.str(name);
        w.u8(0);
        w.u32(static_cast<uint32_t>(refs.size()));
        w.bytes(referents(refs));
        chunk("INST", w.data(), codec);
        ++classes_;
        instances_ += refs.size();
    }
    void prop(uint32_t class_id, std::string_view name, uint8_t type, std::string_view values, Codec codec = Codec::None) {
        ByteWriter w;
        w.u32(class_id);
        w.str(name);
        w.u8(type);
        w.bytes(values);
        chunk("PROP", w.data(), codec);
    }
    void prnt(const std::vector<int32_t>& children, const std::vector<int32_t>& parents, Codec codec = Codec::None) {
        ByteWriter w;
        w.u8(0);
        w.u32(static_cast<uint32_t>(children.size()));
        w.bytes(referents(children));
        w.bytes(referents(parents));
        chunk("PRNT", w.data(), codec);
    }
    void raw_chunk(std::string_view tag, std::string_view data) { chunk(tag, std::string(data), Codec::None); }

    std::string finish() {
        chunk(std::string_view("END\0", 4), "</roblox>", Codec::None);
        ByteWriter w;
        w.bytes(std::string_view("<roblox!\x89\xff\r\n\x1a\n", 14));
        w.u16(0);
        w.u32(classes_);
        w.u32(static_cast<uint32_t>(instances_));
        w.u64(0);
        w.bytes(body_);
        return std::move(w.data());
    }

private:
    void chunk(std::string_view tag, const std::string& data, Codec codec) {
        ByteWriter w;
        w.bytes(tag.substr(0, 4));
        std::string stored = codec == Codec::None ? std::string() : compress(codec, data);
        w.u32(static_cast<uint32_t>(stored.size()));
        w.u32(static_cast<uint32_t>(data.size()));
        w.u32(0);
        w.bytes(codec == Codec::None ? data : stored);
        body_ += w.data();
    }
    std::string body_;
    uint32_t classes_ = 0;
    size_t instances_ = 0;
};

static std::string sample_roblox_binary() {
    using B = RobloxBinaryBuilder;
    B b;
    // Referents: Folder 7, parts 3 and 9, ObjectValue 4.
    b.inst(0, "Folder", {7});
    b.inst(1, "Part", {3, 9}, Codec::Lz4);
    b.inst(2, "ObjectValue", {4}, Codec::Zstd);
    b.inst(3, "Hoverboard", {5});  // a class GoBlocks lacks
    b.prop(0, "Name", 0x01, B::str("Stuff"));
    b.prop(1, "Name", 0x01, B::str("A") + B::str("B"), Codec::Lz4);
    b.prop(1, "Anchored", 0x02, std::string("\x01\x00", 2), Codec::Zstd);
    b.prop(1, "size", 0x0e, B::floats({4, 2}) + B::floats({1, 0.5f}) + B::floats({2, -0.1f}), Codec::Lz4);
    // CFrames: part A unrotated (special code 02), part B a full matrix.
    std::string cf = "\x02";
    cf += '\0';
    ByteWriter m;
    for (float f : {0.f, -1.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f}) m.f32(f);
    cf += m.data();
    cf += B::floats({10, -20}) + B::floats({5, 6}) + B::floats({1e30f, 7});
    b.prop(1, "CFrame", 0x10, cf, Codec::Zstd);
    b.prop(1, "Color3uint8", 0x1a, std::string("\xff\x10" "\x80\x20" "\x00\x30", 6));
    b.prop(1, "Material", 0x12, B::interleave({288, 256}, 4));
    b.prop(1, "Transparency", 0x04, B::floats({0.25f, -0.f}));
    b.prop(1, "Capabilities", 0x21, B::ints({0, 0xABCDEF00}, 8));  // kept raw
    b.prop(1, "Shimmer", 0x7f, "????");                            // a type GoBlocks cannot read
    b.prop(2, "Value", 0x13, B::referents({9}));
    b.prop(2, "Name", 0x01, B::str("Pointer"));
    b.prop(3, "Name", 0x01, B::str("Board"));
    b.prop(3, "Speed", 0x05, std::string("\0\0\0\0\0\0\x24\x40", 8));
    b.raw_chunk("META", std::string("\x01\0\0\0", 4) + B::str("ExplicitAutoJoints") + B::str("true"));
    b.raw_chunk("SIGN", "x");
    b.prnt({3, 9, 4, 5, 7}, {7, 7, 7, 3, -1}, Codec::Lz4);
    return b.finish();
}

static void test_roblox_binary_import() {
    std::string file = sample_roblox_binary();
    CHECK(looks_like_roblox_binary(file));
    LoadResult r = import_roblox_binary(file, FileKind::Model);
    CHECK(r.kind == FileKind::Model && r.roots.size() == 1);
    if (r.roots.size() != 1) return;
    Instance* folder = r.roots[0].get();
    CHECK(folder->class_name() == "Folder" && folder->name() == "Stuff");
    CHECK(folder->children().size() == 3);
    Instance* a = find(folder, "A");
    Instance* b = find(folder, "B");
    Instance* pointer = find(folder, "Pointer");
    CHECK(a && b && pointer);
    if (!a || !b || !pointer) return;
    CHECK(folder->children()[0].get() == a && folder->children()[1].get() == b);  // file order kept
    CHECK(std::get<bool>(a->get("Anchored")) && !std::get<bool>(b->get("Anchored")));
    auto size = std::get<Vector3>(b->get("Size"));
    CHECK(size.x == 2 && size.y == 0.5f && size.z == -0.1f);
    auto ca = std::get<CFrame>(a->get("CFrame"));
    CHECK(ca.pos.x == 10 && ca.pos.y == 5 && ca.pos.z == 1e30f && ca.rot[0] == 1 && ca.rot[4] == 1 && ca.rot[8] == 1);
    auto cb = std::get<CFrame>(b->get("CFrame"));
    CHECK(cb.pos.x == -20 && cb.rot[1] == -1 && cb.rot[3] == 1);
    auto color = std::get<Color3>(a->get("Color"));
    CHECK(color.r == 1 && color.g == 128 / 255.f && color.b == 0);
    CHECK(std::get<EnumValue>(a->get("Material")).value == 288);
    CHECK(std::get<double>(a->get("Transparency")) == 0.25);
    CHECK(raw(b, "Capabilities") && contains(raw(b, "Capabilities")->data, "2882400000"));
    CHECK(std::get<InstanceRef>(pointer->get("Value")).get() == b);
    Instance* board = a->children().empty() ? nullptr : a->children()[0].get();
    CHECK(board && board->preserved() && board->preserved()->original_class == "Hoverboard" && raw(board, "Speed"));
    const ImportReport& rep = *r.import_report;
    CHECK(rep.instance_count == 5);
    CHECK(rep.unsupported_classes.count("Hoverboard"));
    bool noted = false;
    for (const auto& n : rep.notes) noted |= contains(n, "Part.Shimmer");
    CHECK(noted);

    // A native save keeps the raw values; reopening the save keeps them too.
    Instance* roots[] = {folder};
    LoadResult again = read_native_binary(write_native_binary(roots, FileKind::Model));
    Instance* b2 = find(again.roots[0].get(), "B");
    CHECK(b2 && raw(b2, "Capabilities"));

    // Each special rotation code is a proper rotation: X and Y columns are
    // axes and Z is their cross product. Code 03 is 90 degrees about X.
    using B = RobloxBinaryBuilder;
    auto rotated = [&](uint8_t code) {
        B rb;
        rb.inst(0, "Part", {0});
        rb.prop(0, "CFrame", 0x10, std::string(1, static_cast<char>(code)) + B::floats({0}) + B::floats({0}) + B::floats({0}));
        rb.prnt({0}, {-1});
        return std::get<CFrame>(import_roblox_binary(rb.finish(), FileKind::Model).roots[0]->get("CFrame"));
    };
    CFrame x90 = rotated(0x03);
    CHECK(x90.rot[0] == 1 && x90.rot[5] == -1 && x90.rot[7] == 1);
    CFrame y180 = rotated(0x14);
    CHECK(y180.rot[0] == -1 && y180.rot[4] == 1 && y180.rot[8] == -1);
    CHECK(!format_error([&] { rotated(0x04); }).empty());  // X and Y on one axis: not a rotation
}

static void test_damaged_roblox_binary() {
    std::string file = sample_roblox_binary();
    // Cut short anywhere, or with any byte changed: an error or a result,
    // never a crash (the sanitizer builds check the "never").
    for (size_t n = 0; n < file.size(); n += 5)
        CHECK(!format_error([&] { import_roblox_binary(file.substr(0, n), FileKind::Model); }).empty());
    for (size_t i = 0; i < file.size(); ++i) {
        std::string damaged = file;
        damaged[i] = static_cast<char>(damaged[i] ^ 0xA5);
        try {
            import_roblox_binary(damaged, FileKind::Model);
        } catch (const FormatError&) {
        }
    }
    using B = RobloxBinaryBuilder;
    B loop;
    loop.inst(0, "Folder", {1, 2});
    loop.prnt({1, 2}, {2, 1});
    CHECK(contains(format_error([&] { import_roblox_binary(loop.finish(), FileKind::Model); }), "loop"));
    B twice;
    twice.inst(0, "Folder", {1});
    twice.inst(1, "Part", {1});
    CHECK(!format_error([&] { import_roblox_binary(twice.finish(), FileKind::Model); }).empty());
    // A class claiming more instances than any file may hold is refused
    // before anything is allocated for them.
    ByteWriter huge;
    huge.u32(0);
    huge.str("Folder");
    huge.u8(0);
    huge.u32(kMaxFileInstances + 1);
    B many;
    many.raw_chunk("INST", huge.data());
    CHECK(contains(format_error([&] { import_roblox_binary(many.finish(), FileKind::Model); }), "more than"));
    // A chain deeper than GoBlocks opens is refused before it is built.
    B deep;
    std::vector<int32_t> refs, parents;
    for (int i = 0; i < kMaxTreeDepth + 5; ++i) {
        refs.push_back(i);
        parents.push_back(i - 1);
    }
    deep.inst(0, "Folder", refs, Codec::Zstd);
    deep.prnt(refs, parents, Codec::Zstd);
    CHECK(contains(format_error([&] { import_roblox_binary(deep.finish(), FileKind::Model); }), "levels deep"));
}

// ---------------------------------------------------------------- unions

static std::shared_ptr<Instance> block_part(const char* name, Vector3 pos, Vector3 size, Color3 color) {
    auto p = Instance::create("Part", Access::Engine);
    p->set("Name", std::string(name), Access::Engine);
    p->set("CFrame", CFrame{pos}, Access::Engine);
    p->set("Size", size, Access::Engine);
    p->set("Color", color, Access::Engine);
    return p;
}

static double mesh_volume(const Instance& part) {
    auto m = modeling::mesh_for(part);
    double v = 0;
    for (size_t t = 0; m && t < m->indices.size(); t += 3) {
        Vector3 a = m->positions[m->indices[t]], b = m->positions[m->indices[t + 1]], c = m->positions[m->indices[t + 2]];
        // Signed volume of the tetrahedron with the origin: a . (b x c) / 6.
        v += (a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x)) / 6.0;
    }
    return v;
}

// A folder holding: a plain union, a union with a hole cut by a negated
// part, and a union made from another union (nested sources), which has
// since been moved and stretched.
static std::shared_ptr<Instance> solid_modelling_sample() {
    auto folder = Instance::create("Folder", Access::Engine);
    folder->set("Name", std::string("Solids"), Access::Engine);
    auto a = block_part("A", {0, 0, 0}, {2, 2, 2}, {1, 0, 0});
    auto b = block_part("B", {1, 0, 0}, {2, 2, 2}, {0, 0, 1});
    auto plain = modeling::union_parts({a.get(), b.get()}).result;
    plain->set("Name", std::string("Plain"), Access::Engine);
    plain->set_parent(folder.get());

    auto slab = block_part("Slab", {0, 10, 0}, {4, 1, 4}, {0, 1, 0});
    auto hole = block_part("Hole", {0, 10, 0}, {1, 1, 1}, {1, 1, 1});
    auto negated = modeling::negate(*hole).result;
    auto cut = modeling::union_parts({slab.get(), negated.get()}).result;
    cut->set("Name", std::string("Cut"), Access::Engine);
    cut->set_parent(folder.get());

    auto inner = modeling::union_parts({a.get(), b.get()}).result;
    auto extra = block_part("Extra", {0, 0, 3}, {2, 2, 2}, {1, 1, 0});
    auto nested = modeling::union_parts({inner.get(), extra.get()}).result;
    nested->set("Name", std::string("Nested"), Access::Engine);
    CFrame cf = std::get<CFrame>(nested->get("CFrame", Access::Engine));
    cf.pos.y += 20;
    nested->set("CFrame", cf, Access::Engine);
    Vector3 size = std::get<Vector3>(nested->get("Size", Access::Engine));
    nested->set("Size", Vector3{size.x, size.y * 2, size.z}, Access::Engine);
    nested->set_parent(folder.get());
    return folder;
}

static void check_solids_match(Instance* before, Instance* after) {
    for (const char* name : {"Plain", "Cut", "Nested"}) {
        Instance* x = find(before, name);
        Instance* y = find(after, name);
        CHECK(x && y && modeling::operation_data(*y));
        if (!x || !y || !modeling::operation_data(*y)) continue;
        CHECK(std::abs(mesh_volume(*x) - mesh_volume(*y)) < 1e-3);
        auto sx = modeling::separate(*x), sy = modeling::separate(*y);
        CHECK(sx.parts.size() == sy.parts.size());
        for (size_t i = 0; i < sx.parts.size() && i < sy.parts.size(); ++i) {
            auto px = std::get<CFrame>(sx.parts[i]->get("CFrame", Access::Engine)).pos;
            auto py = std::get<CFrame>(sy.parts[i]->get("CFrame", Access::Engine)).pos;
            CHECK(std::abs(px.x - py.x) + std::abs(px.y - py.y) + std::abs(px.z - py.z) < 1e-4);
            CHECK(sx.parts[i]->name() == sy.parts[i]->name());
        }
    }
    // The hole survives: 4x1x4 slab minus a 1x1x1 cube.
    Instance* cut = find(after, "Cut");
    CHECK(cut && std::abs(mesh_volume(*cut) - 15) < 1e-3);
    // Un-negating the negated source still works after a reload.
    auto parts = modeling::separate(*cut).parts;
    CHECK(parts.size() == 2 && parts[1]->is_a("NegateOperation") && modeling::negate(*parts[1]).result);
}

static void test_operations_saved() {
    auto folder = solid_modelling_sample();
    Instance* roots[] = {folder.get()};

    std::string xml = write_native_xml(roots, FileKind::Model);
    CHECK(contains(xml, "features=\"operations\""));
    CHECK(contains(xml, "<Operation>"));
    LoadResult from_xml = read_native_xml(xml);
    CHECK(from_xml.warnings.empty());
    // Opening runs no boolean: each union is built when first needed.
    for (const char* name : {"Plain", "Cut", "Nested"}) {
        Instance* op = find(from_xml.roots[0].get(), name);
        CHECK(op && modeling::operation_data(*op) && !modeling::operation_data(*op)->is_built());
    }
    // Saving again does not need the shapes either.
    CHECK(xml_of(from_xml) == xml);
    CHECK(!modeling::operation_data(*find(from_xml.roots[0].get(), "Nested"))->is_built());
    check_solids_match(folder.get(), from_xml.roots[0].get());

    std::string bin = write_native_binary(roots, FileKind::Model);
    LoadResult from_bin = read_native_binary(bin);
    CHECK(from_bin.warnings.empty());
    check_solids_match(folder.get(), from_bin.roots[0].get());

    // Lossless both ways, and a resave changes nothing.
    CHECK(xml_of(from_xml) == xml && xml_of(from_bin) == xml);
    CHECK(binary_of(from_bin) == bin && binary_of(from_xml) == bin);
}

static void test_damaged_operations() {
    // Operation data on something that is not an operation is dropped.
    const char* on_folder =
        "<goblocks version=\"1\" kind=\"model\" features=\"operations\">\n"
        "  <Item class=\"Folder\" id=\"00000000000000000000000000000001\">\n"
        "    <Properties/>\n"
        "    <Operation>\n"
        "      <Vector3 name=\"OriginalSize\">1 1 1</Vector3>\n"
        "      <CFrame name=\"OriginalCFrame\">0 0 0 1 0 0 0 1 0 0 0 1</CFrame>\n"
        "    </Operation>\n"
        "  </Item>\n"
        "</goblocks>\n";
    LoadResult r = read_native_xml(on_folder);
    CHECK(r.warnings.size() == 1 && contains(r.warnings[0], "not a union"));

    // Sources that cannot be combined: shown as a box, sources kept and
    // saved back.
    const char* bad_source =
        "<goblocks version=\"1\" kind=\"model\" features=\"operations\">\n"
        "  <Item class=\"UnionOperation\" id=\"00000000000000000000000000000001\">\n"
        "    <Properties>\n"
        "      <Vector3 name=\"Size\">2 3 4</Vector3>\n"
        "    </Properties>\n"
        "    <Operation>\n"
        "      <Vector3 name=\"OriginalSize\">2 3 4</Vector3>\n"
        "      <CFrame name=\"OriginalCFrame\">0 0 0 1 0 0 0 1 0 0 0 1</CFrame>\n"
        "      <Item class=\"Folder\" id=\"00000000000000000000000000000002\">\n"
        "        <Properties/>\n"
        "      </Item>\n"
        "    </Operation>\n"
        "  </Item>\n"
        "</goblocks>\n";
    LoadResult boxed = read_native_xml(bad_source);
    CHECK(boxed.warnings.size() == 1 && contains(boxed.warnings[0], "shown as a box"));
    CHECK(std::abs(mesh_volume(*boxed.roots[0]) - 24) < 1e-3);
    CHECK(contains(xml_of(boxed), "<Item class=\"Folder\" id=\"00000000000000000000000000000002\">"));

    // Operations nested past the limit are refused, not followed.
    std::string deep = "<goblocks version=\"1\" kind=\"model\" features=\"operations\">\n";
    std::string tail;
    for (int i = 0; i < kMaxOperationNesting + 2; ++i) {
        char id[40];
        std::snprintf(id, sizeof id, "%032x", i + 1);
        deep += std::string("<Item class=\"UnionOperation\" id=\"") + id + "\"><Properties/><Operation>"
                "<Vector3 name=\"OriginalSize\">1 1 1</Vector3>"
                "<CFrame name=\"OriginalCFrame\">0 0 0 1 0 0 0 1 0 0 0 1</CFrame>\n";
        tail += "</Operation></Item>\n";
    }
    deep += tail + "</goblocks>\n";
    CHECK(contains(format_error([&] { read_native_xml(deep); }), "nested more than"));
}

static void test_files() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / ("goblocks-test-" + InstanceId::generate().to_string());
    fs::create_directories(dir);
    auto game = sample_place();
    Instance* roots[] = {game.get()};

    CHECK(contains(format_error([&] { save_file(dir / "x.rbxlx", roots); }), "does not save Roblox"));
    CHECK(!format_error([&] { save_file(dir / "x.txt", roots); }).empty());
    CHECK(!format_error([&] { open_file(dir / "missing.rbxl"); }).empty());

    save_file(dir / "place.gbpx", roots);
    CHECK(!fs::exists(dir / "place.gbpx.saving"));
    LoadResult r = open_file(dir / "place.gbpx");
    CHECK(r.kind == FileKind::Place && find(r.roots[0].get(), "Base"));

    // A model file holds loose instances.
    Instance* model[] = {find(game.get(), "Tower")};
    save_file(dir / "tower.GBMX", model);
    LoadResult m = open_file(dir / "tower.GBMX");
    CHECK(m.kind == FileKind::Model && m.roots.size() == 1 && m.roots[0]->name() == "Tower");

    // Binary is the default save; a renamed file opens by its contents.
    save_file(dir / "place.gbp", roots);
    LoadResult b = open_file(dir / "place.gbp");
    CHECK(b.kind == FileKind::Place && find(b.roots[0].get(), "Base"));
    fs::rename(dir / "place.gbp", dir / "renamed.gbpx");
    CHECK(open_file(dir / "renamed.gbpx").roots.size() == 1);

    // Roblox binary opens under its own extension, and also when it hides
    // behind an XML one (Studio users rename files).
    std::ofstream(dir / "board.rbxm", std::ios::binary) << sample_roblox_binary();
    CHECK(open_file(dir / "board.rbxm").roots.size() == 1);
    std::ofstream(dir / "board.rbxmx", std::ios::binary) << sample_roblox_binary();
    CHECK(open_file(dir / "board.rbxmx").roots.size() == 1);

    LoadResult imported = open_file(std::string(GOBLOCKS_TEST_DATA) + "/roblox/sample.rbxlx");
    CHECK(imported.import_report && imported.import_report->unsupported_classes.size() == 1);
    fs::remove_all(dir);
}

// Joints that move (design note 0013) keep their attachments, an infinite
// MaxForce and their enum in both native formats.
static void test_constraints_saved() {
    auto model = Instance::create("Model");
    auto part = Instance::create("Part");
    part->set_parent(model.get());
    auto a0 = Instance::create("Attachment");
    a0->set_parent(part.get());
    auto a1 = Instance::create("Attachment");
    a1->set_parent(part.get());
    auto hinge = Instance::create("HingeConstraint");
    hinge->set("Attachment0", InstanceRef{a0.get()});
    hinge->set("Attachment1", InstanceRef{a1.get()});
    hinge->set("ActuatorType", EnumValue{"ActuatorType", 2});
    hinge->set("LowerAngle", 20.0);
    hinge->set_parent(model.get());
    auto spring = Instance::create("SpringConstraint");
    spring->set_parent(model.get());
    Instance* roots[] = {model.get()};
    for (int binary = 0; binary < 2; ++binary) {
        LoadResult loaded = binary ? read_native_binary(write_native_binary(roots, FileKind::Model))
                                   : read_native_xml(write_native_xml(roots, FileKind::Model));
        CHECK(loaded.roots.size() == 1);
        if (loaded.roots.size() != 1) continue;
        Instance* m = loaded.roots[0].get();
        Instance* h = find(m, "HingeConstraint");
        Instance* s = find(m, "SpringConstraint");
        CHECK(h && s && !h->preserved());
        if (!h || !s) continue;
        Instance* att = std::get<InstanceRef>(h->get("Attachment0")).get();
        CHECK(att && att->class_name() == "Attachment" && att->parent() == find(m, "Part"));
        CHECK(std::get<InstanceRef>(h->get("Attachment1")).get() != att);
        CHECK(std::get<EnumValue>(h->get("ActuatorType")).value == 2);
        CHECK(std::get<double>(h->get("LowerAngle")) == 20);
        CHECK(std::isinf(std::get<double>(s->get("MaxForce"))));
        CHECK(std::get<double>(s->get("FreeLength")) == 1);
    }
}

int main() {
    try {
        test_xml();
        test_base64_and_ids();
        test_native_round_trip();
        test_native_refusals_and_unknowns();
        test_roblox_import();
        test_damaged_and_extreme_input();
        test_old_joints_become_welds();
        test_native_binary();
        test_unknown_data_survives();
        test_damaged_binary();
        test_roblox_binary_import();
        test_damaged_roblox_binary();
        test_operations_saved();
        test_damaged_operations();
        test_files();
        test_constraints_saved();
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
