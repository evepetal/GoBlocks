#include "roblox_xml.hpp"

#include <cmath>
#include <cstring>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "base64.hpp"
#include "format_error.hpp"
#include "roblox_attributes.hpp"
#include "value_text.hpp"

namespace goblocks::formats {
namespace {

using T = api::ValueType;

// ---------------------------------------------------------------- property names
//
// Roblox files store some properties under a name other than their API
// name (often an older spelling). Each row maps one file name to the API
// name for instances of `owner` or its subclasses. Rows marked "unverified"
// come from research that could not confirm them against a real file;
// a wrong row is harmless (the property is simply kept raw).
enum class Transform { None, InvertBool, TimeOfDayToClockTime };
struct Alias {
    const char* owner;
    const char* file_name;
    const char* api_name;
    Transform transform = Transform::None;
};
const Alias kAliases[] = {
    {"BasePart", "Color3uint8", "Color"},
    {"BasePart", "size", "Size"},
    {"BasePart", "MaterialVariantSerialized", "MaterialVariant"},
    {"BasePart", "Velocity", "AssemblyLinearVelocity"},        // unverified
    {"BasePart", "RotVelocity", "AssemblyAngularVelocity"},    // unverified
    {"Part", "shape", "Shape"},
    {"BaseScript", "Disabled", "Enabled", Transform::InvertBool},  // GoBlocks stores Enabled
    {"Decal", "TextureContent", "Texture"},
    {"Sky", "SunTextureContent", "SunTextureId"},
    {"Sky", "MoonTextureContent", "MoonTextureId"},
    {"Sky", "SkyboxBkContent", "SkyboxBk"},
    {"Sky", "SkyboxDnContent", "SkyboxDn"},
    {"Sky", "SkyboxFtContent", "SkyboxFt"},
    {"Sky", "SkyboxLfContent", "SkyboxLf"},
    {"Sky", "SkyboxRtContent", "SkyboxRt"},
    {"Sky", "SkyboxUpContent", "SkyboxUp"},
    {"Humanoid", "Health_XML", "Health"},                      // unverified
    {"Model", "WorldPivotData", "WorldPivot"},                 // unverified
    // Lighting saves the time of day as text; GoBlocks saves ClockTime.
    {"Lighting", "TimeOfDay", "ClockTime", Transform::TimeOfDayToClockTime},
};

// Old joint classes that GoBlocks does not have. Each holds Part0, Part1, C0
// and C1 like a Weld and is rigid in practice, so the importer makes a Weld
// (keeping the Name) and the parts stay together in Play. Glue's face
// properties have no Weld equivalent and are kept raw.
const char* const kOldWeldClasses[] = {"Snap", "Glue", "ManualWeld", "ManualGlue"};

// ---------------------------------------------------------------- value conversion

std::optional<double> number_child(const XmlNode& n, std::string_view name) {
    const XmlNode* c = n.child_nocase(name);
    return c ? parse_double(c->text) : std::nullopt;
}

std::optional<float> float_child(const XmlNode& n, std::string_view name) {
    auto d = number_child(n, name);
    return d ? std::optional<float>(to_float(*d)) : std::nullopt;
}

std::optional<CFrame> read_cframe(const XmlNode& n) {
    static const char* const kRot[] = {"R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22"};
    CFrame c;
    auto x = float_child(n, "X"), y = float_child(n, "Y"), z = float_child(n, "Z");
    if (!x || !y || !z) return std::nullopt;
    c.pos = {*x, *y, *z};
    for (size_t i = 0; i < 9; ++i) {
        auto r = float_child(n, kRot[i]);
        if (!r) return std::nullopt;
        c.rot[i] = *r;
    }
    return c;
}

// Color3uint8: one 32-bit number with red, green and blue in the low three
// bytes (the top byte is normally FF and carries nothing).
std::optional<Color3> packed_color(std::string_view text) {
    auto n = parse_int(text);
    if (!n || *n < 0 || *n > 0xFFFFFFFFll) return std::nullopt;
    auto v = static_cast<uint32_t>(*n);
    return Color3{((v >> 16) & 0xFF) / 255.f, ((v >> 8) & 0xFF) / 255.f, (v & 0xFF) / 255.f};
}

// "14:30:00" -> 14.5. Negative or over-24 values wrap, as the engine does.
std::optional<double> clock_time(std::string_view text) {
    double parts[3] = {0, 0, 0};
    int count = 0;
    size_t start = 0;
    while (start <= text.size() && count < 3) {
        size_t colon = text.find(':', start);
        std::string_view piece = text.substr(start, colon == std::string_view::npos ? std::string_view::npos : colon - start);
        auto d = parse_double(piece);
        if (!d) return std::nullopt;
        parts[count++] = *d;
        if (colon == std::string_view::npos) break;
        start = colon + 1;
    }
    double hours = parts[0] + parts[1] / 60.0 + parts[2] / 3600.0;
    if (!std::isfinite(hours)) return std::nullopt;
    hours = std::fmod(hours, 24.0);
    return hours < 0 ? hours + 24.0 : hours;
}

// Converts a Roblox value element to the type the property expects.
std::optional<Value> convert(const XmlNode& e, const api::PropInfo& prop, const RefResolver& refs) {
    const std::string& tag = e.name;
    switch (prop.type) {
        case T::Bool:
            if (tag != "bool") return std::nullopt;
            if (e.text == "true") return Value{true};
            if (e.text == "false") return Value{false};
            return std::nullopt;
        case T::Int:
            if (tag != "int" && tag != "int64") return std::nullopt;
            if (auto n = parse_int(e.text)) return Value{*n};
            return std::nullopt;
        case T::Float:
        case T::Double:
            if (tag != "float" && tag != "double" && tag != "int") return std::nullopt;
            if (auto d = parse_double(e.text)) return Value{*d};
            return std::nullopt;
        case T::String:
        case T::Source:
            if (tag == "string" || tag == "ProtectedString") return Value{e.text};
            return std::nullopt;
        case T::Content:
            if (tag == "string") return Value{e.text};
            // "ContentId" is the same element under the name Roblox uses
            // since it renamed the old Content type.
            if (tag != "Content" && tag != "ContentId") return std::nullopt;
            // One child: <url> (older files) or <uri> holding the text, or
            // <null/> for no content. A <Ref> child (an in-file object) has
            // no GoBlocks equivalent yet.
            if (e.children.empty()) return Value{e.text};
            if (const XmlNode* u = e.child("url")) return Value{u->text};
            if (const XmlNode* u = e.child("uri")) return Value{u->text};
            if (e.child("null")) return Value{std::string()};
            return std::nullopt;
        case T::Color3:
            if (tag == "Color3uint8") {
                if (auto c = packed_color(e.text)) return Value{*c};
                return std::nullopt;
            }
            if (tag != "Color3") return std::nullopt;
            if (e.children.empty()) {  // very old files pack Color3 like Color3uint8
                if (auto c = packed_color(e.text)) return Value{*c};
                return std::nullopt;
            } else {
                auto r = float_child(e, "R"), g = float_child(e, "G"), b = float_child(e, "B");
                if (!r || !g || !b) return std::nullopt;
                return Value{Color3{*r, *g, *b}};
            }
        case T::BrickColor:
            if (tag != "int" && tag != "BrickColor") return std::nullopt;
            if (auto n = parse_int(e.text))
                if (auto n32 = to_int32(*n)) return Value{BrickColor{*n32}};
            return std::nullopt;
        case T::Vector2: {
            if (tag != "Vector2") return std::nullopt;
            auto x = float_child(e, "X"), y = float_child(e, "Y");
            if (!x || !y) return std::nullopt;
            return Value{Vector2{*x, *y}};
        }
        case T::Vector3: {
            if (tag != "Vector3") return std::nullopt;
            auto x = float_child(e, "X"), y = float_child(e, "Y"), z = float_child(e, "Z");
            if (!x || !y || !z) return std::nullopt;
            return Value{Vector3{*x, *y, *z}};
        }
        case T::CFrame: {
            const XmlNode* src = &e;
            if (tag == "OptionalCoordinateFrame") {
                src = e.child("CFrame");
                if (!src) return std::nullopt;  // "no value": GoBlocks properties always have one
            } else if (tag != "CoordinateFrame") {
                return std::nullopt;
            }
            if (auto c = read_cframe(*src)) return Value{*c};
            return std::nullopt;
        }
        case T::UDim: {
            if (tag != "UDim") return std::nullopt;
            auto s = float_child(e, "S");
            auto o = number_child(e, "O");
            auto o32 = o ? to_int32(*o) : std::nullopt;
            if (!s || !o32) return std::nullopt;
            return Value{UDim{*s, *o32}};
        }
        case T::UDim2: {
            if (tag != "UDim2") return std::nullopt;
            auto xs = float_child(e, "XS"), ys = float_child(e, "YS");
            auto xo = number_child(e, "XO"), yo = number_child(e, "YO");
            auto xo32 = xo ? to_int32(*xo) : std::nullopt, yo32 = yo ? to_int32(*yo) : std::nullopt;
            if (!xs || !ys || !xo32 || !yo32) return std::nullopt;
            return Value{UDim2{{*xs, *xo32}, {*ys, *yo32}}};
        }
        case T::Rect: {
            if (tag != "Rect2D" && tag != "Rect") return std::nullopt;
            const XmlNode* mn = e.child_nocase("min");
            const XmlNode* mx = e.child_nocase("max");
            if (!mn || !mx) return std::nullopt;
            auto x0 = float_child(*mn, "X"), y0 = float_child(*mn, "Y");
            auto x1 = float_child(*mx, "X"), y1 = float_child(*mx, "Y");
            if (!x0 || !y0 || !x1 || !y1) return std::nullopt;
            return Value{Rect{{*x0, *y0}, {*x1, *y1}}};
        }
        case T::Faces: {
            if (tag != "Faces") return std::nullopt;
            auto m = number_child(e, "faces");
            auto m32 = m ? to_int32(*m) : std::nullopt;
            if (!m32 || *m32 < 0 || *m32 > 63) return std::nullopt;
            return Value{Faces{static_cast<uint8_t>(*m32)}};
        }
        case T::NumberRange: {
            if (tag != "NumberRange") return std::nullopt;
            if (auto q = parse_number_range(e.text)) return Value{*q};
            return std::nullopt;
        }
        case T::NumberSequence:
            if (tag != "NumberSequence") return std::nullopt;
            if (auto q = parse_number_sequence(e.text)) return Value{*q};
            return std::nullopt;
        case T::ColorSequence:
            if (tag != "ColorSequence") return std::nullopt;
            if (auto q = parse_color_sequence(e.text)) return Value{*q};
            return std::nullopt;
        case T::PhysicalProperties: {
            if (tag != "PhysicalProperties") return std::nullopt;
            const XmlNode* custom = e.child_nocase("CustomPhysics");
            if (!custom) return std::nullopt;
            if (custom->text == "false") return Value{std::optional<PhysicalProperties>{}};
            if (custom->text != "true") return std::nullopt;
            PhysicalProperties p;
            auto d = float_child(e, "Density"), f = float_child(e, "Friction"), el = float_child(e, "Elasticity");
            auto fw = float_child(e, "FrictionWeight"), ew = float_child(e, "ElasticityWeight");
            if (!d || !f || !el || !fw || !ew) return std::nullopt;
            p = {*d, *f, *el, *fw, *ew};
            return Value{std::optional<PhysicalProperties>{p}};
        }
        case T::Enum: {
            if (tag != "token") return std::nullopt;
            auto n = parse_int(e.text);
            const api::EnumInfo* info = Reflection::get().find_enum(prop.type_arg);
            if (!n || !info) return std::nullopt;
            for (uint16_t i = 0; i < info->count; ++i)
                if (info->items[i].value == *n) return Value{EnumValue{info->name, info->items[i].value}};
            return std::nullopt;  // a value GoBlocks does not know: keep it raw
        }
        case T::Ref: {
            if (tag != "Ref") return std::nullopt;
            if (e.text.empty() || e.text == "null") return Value{InstanceRef{}};
            auto target = refs(e.text);
            if (!target) return std::nullopt;  // points outside the file
            return Value{InstanceRef{*target}};
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- import

std::string type_of(const XmlNode& e) { return e.name; }

void keep_raw(Instance& inst, const XmlNode& element) {
    RawProperty raw;
    const std::string* name = element.attribute("name");
    raw.name = name ? *name : std::string();
    raw.type = element.name;
    raw.origin = kRobloxXmlOrigin;
    write_xml_element(raw.data, element, 0);
    inst.preserved_data().properties.push_back(std::move(raw));
}

class Importer {
public:
    Importer(FileKind kind) { result_.kind = kind; result_.import_report.emplace(); }

    LoadResult run(const XmlNode& root) {
        if (root.name != "roblox") throw FormatError{"This is not a Roblox XML file (it does not start with <roblox>)."};
        const std::string* version = root.attribute("version");
        if (!version || *version != "4")
            report().notes.push_back("The file says it is Roblox XML version " +
                                     (version ? *version : std::string("(none)")) +
                                     "; GoBlocks reads version 4 and tried anyway.");

        for (const XmlNode& c : root.children)
            if (c.name == "SharedStrings") read_shared_strings(c);

        // Pass 1: every instance, so references can point anywhere.
        std::shared_ptr<Instance> place;
        if (result_.kind == FileKind::Place) {
            place = Instance::create("DataModel", Access::Engine);
            result_.roots.push_back(place);
        }
        for (const XmlNode& c : root.children) {
            if (c.name != "Item") continue;
            auto inst = create_tree(c, place ? 2 : 1);  // a place's items sit under the DataModel
            if (place) inst->set_parent(place.get());
            else result_.roots.push_back(inst);
        }
        // Pass 2: properties.
        for (auto& [inst, item] : pending_) apply_properties(*inst, *item);
        report().instance_count = static_cast<int>(pending_.size());
        for (const auto& [cls, n] : converted_)
            report().notes.push_back("Turned " + std::to_string(n) + " old " + cls + " joint" + (n == 1 ? "" : "s") +
                                     " into Weld" + (n == 1 ? "" : "s") + ".");
        warn_duplicate_services(result_);
        return std::move(result_);
    }

private:
    ImportReport& report() { return *result_.import_report; }

    void read_shared_strings(const XmlNode& block) {
        for (const XmlNode& s : block.children) {
            const std::string* key = s.attribute("md5");
            if (s.name != "SharedString" || !key) continue;
            if (auto bytes = base64_decode(s.text)) shared_[*key] = std::move(*bytes);
        }
    }

    // Creates the instances for an <Item> and every <Item> inside it, with
    // an explicit stack so deep files cost heap, not call stack.
    std::shared_ptr<Instance> create_tree(const XmlNode& top, int top_depth) {
        std::shared_ptr<Instance> root;
        std::vector<std::tuple<const XmlNode*, Instance*, int>> stack{{&top, nullptr, top_depth}};
        while (!stack.empty()) {
            auto [item, parent, depth] = stack.back();
            stack.pop_back();
            if (depth > kMaxTreeDepth)
                throw FormatError{"Instances in this file are nested more than " + std::to_string(kMaxTreeDepth) +
                                  " levels deep, which GoBlocks cannot open."};
            std::shared_ptr<Instance> inst = create_one(*item);
            if (parent) inst->set_parent(parent);
            else root = inst;
            for (auto it = item->children.rbegin(); it != item->children.rend(); ++it)
                if (it->name == "Item") stack.emplace_back(&*it, inst.get(), depth + 1);
        }
        return root;
    }

    std::shared_ptr<Instance> create_one(const XmlNode& item) {
        const std::string* cls = item.attribute("class");
        std::string class_name = cls ? *cls : std::string();
        const Reflection& r = Reflection::get();
        const api::ClassInfo* info = r.find_class(class_name);
        std::shared_ptr<Instance> inst;
        for (const char* old : kOldWeldClasses)
            if (class_name == old) {
                ++converted_[class_name];
                class_name = "Weld";
                info = r.find_class(class_name);
            }
        if (info && !(info->flags & api::Abstract) && class_name != "UnsupportedInstance") {
            inst = Instance::create(class_name, Access::Engine);
        } else {
            // Kept as a stand-in so its children, properties and the
            // references to it all survive.
            inst = Instance::create("UnsupportedInstance", Access::Engine);
            inst->preserved_data().original_class = class_name;
            if (r.is_excluded(class_name)) ++report().online_classes[class_name];
            else ++report().unsupported_classes[class_name];
        }

        if (const std::string* ref = item.attribute("referent")) {
            if (auto id = id_from_referent(*ref); id && used_ids_.insert(*id).second) inst->set_id(*id);
            if (!referents_.emplace(*ref, inst.get()).second)
                result_.warnings.push_back("Two instances share the referent " + *ref + "; references go to the first.");
        }
        used_ids_.insert(inst->id());
        pending_.emplace_back(inst.get(), &item);
        return inst;
    }

    void apply_properties(Instance& inst, const XmlNode& item) {
        const XmlNode* props = item.child("Properties");
        if (!props) return;
        RefResolver refs = [this](std::string_view referent) -> std::optional<Instance*> {
            auto it = referents_.find(std::string(referent));
            if (it == referents_.end()) return std::nullopt;
            return it->second;
        };
        bool unsupported_class = inst.preserved() && !inst.preserved()->original_class.empty();
        std::string owner = unsupported_class ? inst.preserved()->original_class : std::string(inst.class_name());

        for (const XmlNode& original : props->children) {
            XmlNode e = original;
            const std::string* name_attr = e.attribute("name");
            std::string name = name_attr ? *name_attr : std::string();

            // A SharedString (or NetAssetRef, which uses the same table)
            // names an entry in the file's table, which a native save does
            // not keep: carry the bytes inline instead.
            if (e.name == "SharedString" || e.name == "NetAssetRef") {
                auto it = shared_.find(e.text);
                if (it != shared_.end()) {
                    e.text = base64_encode(it->second);
                    e.set_attribute("inline", "true");
                }
            }

            // A stand-in still takes the properties every instance has
            // (Name, Archivable); the rest are kept without being listed
            // one by one, since the class itself is already in the report.
            if (name == "AttributesSerialize" && e.name == "BinaryString") {
                if (read_attributes(inst, e)) continue;
            } else if (name == "Tags" && e.name == "BinaryString") {
                if (read_tags(inst, e)) continue;
            } else if (apply_roblox_property(inst, e, refs)) {
                continue;
            } else if (!unsupported_class) {
                if (known_property(inst, name, e.name)) {
                    ++report().unreadable_values[owner + "." + name + " (" + e.name + ")"];
                } else {
                    ++report().unsupported_properties[owner + "." + name + " (" + type_of(e) + ")"];
                }
            }
            keep_raw(inst, e);
        }
    }

    // True when the file's property maps to a saved GoBlocks property, so a
    // failure to apply it means the value, not the property, was the problem.
    static bool known_property(const Instance& inst, const std::string& file_name, const std::string& tag) {
        (void)tag;
        const Reflection& r = Reflection::get();
        std::string api_name = file_name;
        for (const Alias& a : kAliases)
            if (file_name == a.file_name && inst.is_a(a.owner)) api_name = a.api_name;
        const api::PropInfo* p = r.find_property(inst.class_info(), api_name);
        return p && !(p->flags & api::NoSave);
    }

    // Roblox files keep tags as one Base64 blob, separated by zero bytes.
    bool read_tags(Instance& inst, const XmlNode& e) {
        auto bytes = base64_decode(e.text);
        if (!bytes) return false;
        std::string tag;
        try {
            for (size_t i = 0; i <= bytes->size(); ++i) {
                if (i == bytes->size() || (*bytes)[i] == 0) {
                    if (!tag.empty()) inst.add_tag(tag);
                    tag.clear();
                } else {
                    tag += char((*bytes)[i]);
                }
            }
        } catch (const PropertyError&) {
            return false;  // a tag with a line break: kept raw instead
        }
        return true;
    }

    // Instance attributes arrive as one Base64 blob. All of them are taken
    // or none: a half-read blob kept raw would bring the rest back twice.
    bool read_attributes(Instance& inst, const XmlNode& e) {
        auto bytes = base64_decode(e.text);
        std::string why;
        if (bytes) {
            auto attrs = decode_roblox_attributes(*bytes, &why);
            if (attrs) {
                try {
                    for (auto& [k, v] : *attrs) inst.set_attribute(k, v);
                    return true;
                } catch (const PropertyError& err) {
                    why = err.message;
                }
            }
        } else {
            why = "not valid Base64";
        }
        ++report().unreadable_values[std::string(inst.class_name()) + " attributes (" + why + ")"];
        return false;
    }

    LoadResult result_;
    std::map<std::string, int> converted_;  // old joint class -> count turned into Welds
    std::unordered_map<std::string, std::string> shared_;
    std::unordered_map<std::string, Instance*> referents_;
    std::unordered_set<InstanceId, InstanceIdHash> used_ids_;
    std::vector<std::pair<Instance*, const XmlNode*>> pending_;
};

}  // namespace

std::optional<InstanceId> id_from_referent(std::string_view referent) {
    if (referent.size() == 35 && referent.substr(0, 3) == "RBX") {
        auto id = InstanceId::parse(referent.substr(3));
        if (id && !id->is_null()) return id;
    }
    return std::nullopt;
}

bool apply_roblox_property(Instance& instance, const XmlNode& element, const RefResolver& refs) {
    const std::string* name_attr = element.attribute("name");
    if (!name_attr) return false;
    std::string api_name = *name_attr;
    Transform transform = Transform::None;
    for (const Alias& a : kAliases)
        if (*name_attr == a.file_name && instance.is_a(a.owner)) {
            api_name = a.api_name;
            transform = a.transform;
            break;
        }
    const api::PropInfo* prop = Reflection::get().find_property(instance.class_info(), api_name);
    // A nosave property would be dropped by the next native save, so it is
    // better kept raw (unless an alias turns it into a saved one).
    if (!prop || (prop->flags & api::NoSave)) return false;

    std::optional<Value> value;
    if (transform == Transform::TimeOfDayToClockTime) {
        if (element.name == "string")
            if (auto h = clock_time(element.text)) value = Value{*h};
    } else {
        value = convert(element, *prop, refs);
        if (value && transform == Transform::InvertBool) {
            if (auto* b = std::get_if<bool>(&*value)) *b = !*b;
        }
    }
    if (!value) return false;
    try {
        instance.set(api_name, std::move(*value), Access::Engine);
        return true;
    } catch (const PropertyError&) {
        return false;
    }
}

LoadResult import_roblox_xml(std::string_view text, FileKind kind) { return Importer(kind).run(parse_xml(text)); }

LoadResult import_roblox_document(const XmlNode& root, FileKind kind) { return Importer(kind).run(root); }

std::string ImportReport::to_text() const {
    std::string out = "Imported " + std::to_string(instance_count) + " instance" + (instance_count == 1 ? "" : "s") + ".\n";
    if (clean()) return out + "Everything in the file is supported.\n";
    auto section = [&](const char* title, const std::map<std::string, int>& items) {
        if (items.empty()) return;
        out += title;
        out += '\n';
        for (const auto& [what, n] : items) {
            out += "  " + what;
            if (n > 1) out += " x" + std::to_string(n);
            out += '\n';
        }
    };
    section("Classes GoBlocks does not support yet (kept, and saved back unchanged):", unsupported_classes);
    section("Left out because they need an online service (kept, never run):", online_classes);
    section("Properties GoBlocks does not support yet (kept, and saved back unchanged):", unsupported_properties);
    section("Values GoBlocks could not read (kept, and saved back unchanged):", unreadable_values);
    for (const auto& n : notes) out += n + '\n';
    return out;
}

}  // namespace goblocks::formats
