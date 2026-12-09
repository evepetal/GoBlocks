#include "native_binary.hpp"

#include <unordered_map>
#include <unordered_set>

#include "binary_io.hpp"
#include "format_error.hpp"
#include "native_common.hpp"
#include "operations.hpp"
#include "roblox_xml.hpp"
#include "value_text.hpp"
#include "xml.hpp"

namespace goblocks::formats {
namespace {

using T = api::ValueType;

// "\x89GBK\r\n\x1a\n": the high byte and line endings catch files damaged
// by text-mode transfers, as in PNG.
constexpr std::string_view kNativeBinaryMagic{"\x89GBK\r\n\x1a\n", 8};

// Chunk tags. A reader skips an unknown chunk whose tag starts with a
// lowercase letter (optional data) and refuses an unknown one starting
// with an uppercase letter (data it would lose).
constexpr std::string_view kChunkFeatures{"FEAT", 4};
constexpr std::string_view kChunkTree{"TREE", 4};
constexpr std::string_view kChunkOperations{"OPER", 4};
constexpr std::string_view kChunkEnd{"END\0", 4};

constexpr uint32_t kNoParent = 0xFFFFFFFFu;

// ---------------------------------------------------------------- values

// One value as bytes, for every type except Ref (written by the caller).
std::string value_bytes(const Value& v) {
    ByteWriter w;
    std::visit(
        [&](const auto& x) {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, bool>) w.u8(x ? 1 : 0);
            else if constexpr (std::is_same_v<X, int64_t>) w.i64(x);
            else if constexpr (std::is_same_v<X, double>) w.f64(x);
            else if constexpr (std::is_same_v<X, std::string>) w.bytes(x);
            else if constexpr (std::is_same_v<X, Color3>) { w.f32(x.r); w.f32(x.g); w.f32(x.b); }
            else if constexpr (std::is_same_v<X, Vector2>) { w.f32(x.x); w.f32(x.y); }
            else if constexpr (std::is_same_v<X, Vector3>) { w.f32(x.x); w.f32(x.y); w.f32(x.z); }
            else if constexpr (std::is_same_v<X, UDim>) { w.f32(x.scale); w.i32(x.offset); }
            else if constexpr (std::is_same_v<X, UDim2>) {
                w.f32(x.x.scale); w.i32(x.x.offset); w.f32(x.y.scale); w.i32(x.y.offset);
            } else if constexpr (std::is_same_v<X, Rect>) { w.f32(x.min.x); w.f32(x.min.y); w.f32(x.max.x); w.f32(x.max.y); }
            else if constexpr (std::is_same_v<X, BrickColor>) w.i32(x.number);
            else if constexpr (std::is_same_v<X, Faces>) w.u8(x.mask);
            else if constexpr (std::is_same_v<X, CFrame>) {
                w.f32(x.pos.x); w.f32(x.pos.y); w.f32(x.pos.z);
                for (float r : x.rot) w.f32(r);
            } else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) {
                w.u8(x ? 1 : 0);
                if (x) { w.f32(x->density); w.f32(x->friction); w.f32(x->elasticity); w.f32(x->friction_weight); w.f32(x->elasticity_weight); }
            } else if constexpr (std::is_same_v<X, EnumValue>) {
                w.str(x.enum_name ? x.enum_name : "");
                w.i32(x.value);
            } else if constexpr (std::is_same_v<X, NumberRange>) { w.f32(x.min); w.f32(x.max); }
            else if constexpr (std::is_same_v<X, NumberSequence>) {
                for (const auto& k : x.keys) { w.f32(k.time); w.f32(k.value); w.f32(k.envelope); }
            } else if constexpr (std::is_same_v<X, ColorSequence>) {
                for (const auto& k : x.keys) { w.f32(k.time); w.f32(k.value.r); w.f32(k.value.g); w.f32(k.value.b); }
            }
        },
        v);
    return std::move(w.data());
}

// Reads value bytes as the given type (not Ref). Nothing if they do not
// fit exactly: wrong length, an enum item that does not exist.
std::optional<Value> read_value(T type, const char* enum_name, std::string_view bytes) {
    try {
        ByteReader r(bytes);
        std::optional<Value> v;
        switch (type) {
            case T::Bool: {
                uint8_t b = r.u8();
                if (b > 1) return std::nullopt;
                v = b == 1;
                break;
            }
            case T::Int: v = r.i64(); break;
            case T::Float:
            case T::Double: v = r.f64(); break;
            case T::String:
            case T::Source:
            case T::Content: v = std::string(r.take(r.remaining())); break;
            case T::Color3: { float a = r.f32(), b = r.f32(); v = Color3{a, b, r.f32()}; break; }
            case T::Vector2: { float a = r.f32(); v = Vector2{a, r.f32()}; break; }
            case T::Vector3: { float a = r.f32(), b = r.f32(); v = Vector3{a, b, r.f32()}; break; }
            case T::UDim: { float s = r.f32(); v = UDim{s, r.i32()}; break; }
            case T::UDim2: {
                float xs = r.f32(); int32_t xo = r.i32(); float ys = r.f32();
                v = UDim2{{xs, xo}, {ys, r.i32()}};
                break;
            }
            case T::Rect: { float a = r.f32(), b = r.f32(), c = r.f32(); v = Rect{{a, b}, {c, r.f32()}}; break; }
            case T::BrickColor: v = BrickColor{r.i32()}; break;
            case T::Faces: {
                uint8_t m = r.u8();
                if (m > 63) return std::nullopt;
                v = Faces{m};
                break;
            }
            case T::CFrame: {
                CFrame c;
                c.pos.x = r.f32(); c.pos.y = r.f32(); c.pos.z = r.f32();
                for (float& f : c.rot) f = r.f32();
                v = c;
                break;
            }
            case T::PhysicalProperties: {
                uint8_t custom = r.u8();
                if (custom > 1) return std::nullopt;
                if (!custom) { v = std::optional<PhysicalProperties>{}; break; }
                PhysicalProperties p;
                p.density = r.f32(); p.friction = r.f32(); p.elasticity = r.f32();
                p.friction_weight = r.f32(); p.elasticity_weight = r.f32();
                v = std::optional<PhysicalProperties>{p};
                break;
            }
            case T::Enum: {
                std::string name = r.str();
                int32_t value = r.i32();
                if (enum_name && name != enum_name) return std::nullopt;
                const api::EnumInfo* info = Reflection::get().find_enum(name);
                bool known = false;
                for (uint16_t i = 0; info && i < info->count; ++i) known |= info->items[i].value == value;
                if (!known) return std::nullopt;
                v = EnumValue{info->name, value};
                break;
            }
            case T::NumberRange: { float a = r.f32(); v = NumberRange{a, r.f32()}; break; }
            // Sequences fill the whole value, keypoint after keypoint.
            case T::NumberSequence: {
                NumberSequence q;
                while (!r.done()) {
                    float t = r.f32(), val = r.f32();
                    q.keys.push_back({t, val, r.f32()});
                }
                if (!keypoints_valid(q)) return std::nullopt;
                v = std::move(q);
                break;
            }
            case T::ColorSequence: {
                ColorSequence q;
                while (!r.done()) {
                    float t = r.f32(), cr = r.f32(), cg = r.f32();
                    q.keys.push_back({t, {cr, cg, r.f32()}});
                }
                if (!keypoints_valid(q)) return std::nullopt;
                v = std::move(q);
                break;
            }
            case T::Ref: return std::nullopt;
        }
        if (!r.done()) return std::nullopt;  // trailing bytes: not this type
        return v;
    } catch (const FormatError&) {
        return std::nullopt;  // too short
    }
}

// The value type an attribute's Value holds, for writing its tag.
T attribute_type(const Value& v) {
    return std::visit(
        [](const auto& x) -> T {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, bool>) return T::Bool;
            else if constexpr (std::is_same_v<X, int64_t>) return T::Int;
            else if constexpr (std::is_same_v<X, std::string>) return T::String;
            else if constexpr (std::is_same_v<X, Color3>) return T::Color3;
            else if constexpr (std::is_same_v<X, Vector2>) return T::Vector2;
            else if constexpr (std::is_same_v<X, Vector3>) return T::Vector3;
            else if constexpr (std::is_same_v<X, UDim>) return T::UDim;
            else if constexpr (std::is_same_v<X, UDim2>) return T::UDim2;
            else if constexpr (std::is_same_v<X, Rect>) return T::Rect;
            else if constexpr (std::is_same_v<X, BrickColor>) return T::BrickColor;
            else if constexpr (std::is_same_v<X, Faces>) return T::Faces;
            else if constexpr (std::is_same_v<X, CFrame>) return T::CFrame;
            else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) return T::PhysicalProperties;
            else if constexpr (std::is_same_v<X, EnumValue>) return T::Enum;
            else return T::Double;
        },
        v);
}

// Tag text back to a type, for attributes and checking property tags.
std::optional<T> tag_type(std::string_view tag) {
    static const T kAll[] = {T::Bool, T::BrickColor, T::CFrame, T::Color3, T::Content, T::Double, T::Faces,
                             T::Float, T::Int, T::PhysicalProperties, T::Rect, T::Source, T::String,
                             T::NumberRange, T::NumberSequence, T::ColorSequence,
                             T::UDim, T::UDim2, T::Vector2, T::Vector3, T::Ref, T::Enum};
    for (T t : kAll)
        if (tag == type_tag(t)) return t;
    return std::nullopt;
}

// ---------------------------------------------------------------- writing

class NativeBinaryWriter {
public:
    NativeBinaryWriter(FileKind kind, std::vector<std::string>* warnings) : kind_(kind), warnings_(warnings) {}

    std::string run(std::span<Instance* const> roots, Codec codec) {
        if (kind_ == FileKind::Place && (roots.size() != 1 || !roots[0]->is_a("DataModel")))
            throw FormatError{"A place file holds exactly one DataModel."};
        // Pre-order list of saved instances; references use the IDs.
        std::vector<std::pair<Instance*, uint32_t>> order;  // instance, parent index
        for (Instance* root : roots) collect(*root, order);

        ByteWriter tree;
        tree.u32(static_cast<uint32_t>(order.size()));
        for (auto& [inst, parent] : order) write_instance(tree, *inst, parent);

        // Unions and the like: each one's size and place when made, and its
        // source parts as a nested model file (stored plain: this chunk is
        // compressed as a whole).
        ByteWriter ops;
        uint32_t op_count = 0;
        for (uint32_t i = 0; i < order.size(); ++i) {
            auto op = saved_operation(*order[i].first);
            if (!op) continue;
            ++op_count;
            ops.u32(i);
            ops.bytes(value_bytes(op->original_size));
            ops.bytes(value_bytes(op->original_cframe));
            ops.str(NativeBinaryWriter(FileKind::Model, warnings_).run(op->sources, Codec::None));
        }
        if (op_count) used_.insert(kFeatureOperations);

        ByteWriter feat;
        std::vector<std::string> features;
        for (const char* f : kKnownFeatures)
            if (used_.count(f)) features.emplace_back(f);
        feat.u32(static_cast<uint32_t>(features.size()));
        for (const auto& f : features) feat.str(f);

        ByteWriter out;
        out.bytes(kNativeBinaryMagic);
        out.u16(kNativeBinaryVersion);
        out.u8(kind_ == FileKind::Place ? 0 : 1);
        out.u8(static_cast<uint8_t>(codec));
        out.u32(0);  // reserved
        chunk(out, kChunkFeatures, Codec::None, feat.data());
        chunk(out, kChunkTree, codec, tree.data());
        if (op_count) {
            ByteWriter body;
            body.u32(op_count);
            body.bytes(ops.data());
            chunk(out, kChunkOperations, codec, body.data());
        }
        chunk(out, kChunkEnd, Codec::None, "");
        return std::move(out.data());
    }

private:
    static void chunk(ByteWriter& out, std::string_view tag, Codec codec, const std::string& raw) {
        // The reader refuses chunks over kMaxChunkSize (and sizes are u32),
        // so refuse to write one rather than save a file that cannot open.
        if (raw.size() > kMaxChunkSize)
            throw FormatError{"This place is too large to save as one binary file (over " +
                              std::to_string(kMaxChunkSize >> 20) + " MB of instance data). Save it as XML instead."};
        std::string stored = compress(codec, raw);
        // Fall back to storing it plain when compression does not help.
        if (codec != Codec::None && stored.size() >= raw.size()) {
            codec = Codec::None;
            stored = raw;
        }
        out.bytes(tag);
        out.u8(static_cast<uint8_t>(codec));
        out.u8(0); out.u8(0); out.u8(0);
        out.u32(static_cast<uint32_t>(stored.size()));
        out.u32(static_cast<uint32_t>(raw.size()));
        out.u32(crc32(raw));
        out.bytes(stored);
    }

    void warn(std::string w) {
        if (warnings_) warnings_->push_back(std::move(w));
    }

    void collect(Instance& root, std::vector<std::pair<Instance*, uint32_t>>& order) {
        std::vector<std::tuple<Instance*, uint32_t, int>> stack{{&root, kNoParent, 1}};
        while (!stack.empty()) {
            auto [inst, parent, depth] = stack.back();
            stack.pop_back();
            if (!is_saved(*inst)) continue;
            if (depth > kMaxTreeDepth)
                throw FormatError{inst->name() + " is nested more than " + std::to_string(kMaxTreeDepth) +
                                  " levels deep. GoBlocks cannot save trees that deep; move it nearer the top."};
            if (!ids_.insert(inst->id()).second) {
                inst->set_id(InstanceId::generate());
                ids_.insert(inst->id());
            }
            in_file_.insert(inst);
            auto index = static_cast<uint32_t>(order.size());
            order.emplace_back(inst, parent);
            const auto& children = inst->children();
            for (auto it = children.rbegin(); it != children.rend(); ++it) stack.emplace_back(it->get(), index, depth + 1);
        }
    }

    static void id_bytes(ByteWriter& w, InstanceId id) {
        // Big-endian halves, so the bytes read in the same order as the hex.
        for (int i = 7; i >= 0; --i) w.u8(static_cast<uint8_t>(id.hi >> (8 * i)));
        for (int i = 7; i >= 0; --i) w.u8(static_cast<uint8_t>(id.lo >> (8 * i)));
    }

    void write_instance(ByteWriter& w, Instance& inst, uint32_t parent) {
        w.u32(parent);
        id_bytes(w, inst.id());
        w.str(saved_class_name(inst));

        // Properties: name, type tag, value bytes. Kept values that came
        // from a binary file go back in as the property records they were.
        struct Field { std::string name, tag, bytes; };
        std::vector<Field> props, attrs;
        for (const api::PropInfo* p : inst.modified_properties()) {
            Value v = inst.get(p->name, Access::Engine);
            if (p->type == T::Ref) {
                Instance* target = std::get<InstanceRef>(v).get();
                if (!target) continue;  // empty is the default
                if (!in_file_.count(target)) {
                    warn(inst.name() + "." + p->name + " points to " + target->name() +
                         ", which is not in the file; it was saved as empty.");
                    continue;
                }
                ByteWriter b;
                id_bytes(b, target->id());
                props.push_back({p->name, "Ref", std::move(b.data())});
            } else {
                props.push_back({p->name, type_tag(p->type), value_bytes(v)});
            }
        }
        std::vector<const RawProperty*> raws;
        if (const PreservedData* kept = inst.preserved()) {
            for (const RawProperty& raw : kept->properties) {
                if (raw.origin == kOriginNativeBinary) props.push_back({raw.name, raw.type, raw.data});
                else if (raw.origin == kOriginNativeBinaryAttribute) attrs.push_back({raw.name, raw.type, raw.data});
                else raws.push_back(&raw);
            }
        }
        for (const auto& [name, value] : inst.attributes())
            attrs.push_back({name, type_tag(attribute_type(value)), value_bytes(value)});

        w.u32(static_cast<uint32_t>(props.size()));
        for (const Field& f : props) { w.str(f.name); w.str(f.tag); w.str(f.bytes); }
        if (!attrs.empty()) used_.insert(kFeatureAttributes);
        w.u32(static_cast<uint32_t>(attrs.size()));
        for (const Field& f : attrs) { w.str(f.name); w.str(f.tag); w.str(f.bytes); }
        // Everything else kept (from XML files or a Roblox import) is
        // carried exactly, so converting to XML later restores it as it was.
        w.u32(static_cast<uint32_t>(raws.size()));
        for (const RawProperty* raw : raws) {
            if (raw->origin == kRobloxXmlOrigin) used_.insert(kFeatureRobloxRaw);
            w.str(raw->name); w.str(raw->type); w.str(raw->origin); w.str(raw->data);
        }
    }

    FileKind kind_;
    std::vector<std::string>* warnings_;
    std::unordered_set<InstanceId, InstanceIdHash> ids_;
    std::unordered_set<const Instance*> in_file_;
    std::unordered_set<std::string> used_;
};

// ---------------------------------------------------------------- reading

class NativeBinaryReader {
public:
    LoadResult run(std::string_view bytes) {
        ByteReader r(bytes);
        if (!looks_like_native_binary(bytes)) throw FormatError{"This is not a GoBlocks binary file."};
        r.take(kNativeBinaryMagic.size());
        uint16_t version = r.u16();
        if (version > kNativeBinaryVersion)
            throw FormatError{"This file was saved by a newer GoBlocks (format version " + std::to_string(version) +
                              "). This version reads up to format version " + std::to_string(kNativeBinaryVersion) + "."};
        if (version < 1) throw FormatError{"This GoBlocks file has no valid format version."};
        uint8_t kind = r.u8();
        if (kind > 1) throw FormatError{"This GoBlocks file does not say whether it is a place or a model."};
        result_.kind = kind == 0 ? FileKind::Place : FileKind::Model;
        // The default codec is informational (each chunk names its own);
        // reserved bytes must be zero so a later version can use them.
        if (r.u8() > 2 || r.u32() != 0) throw FormatError{"The file is damaged: its header is wrong."};

        NestedRead level;  // operations nest whole models; this bounds that
        bool have_tree = false, have_features = false, have_operations = false, have_end = false;
        while (!r.done() && !have_end) {
            std::string tag(r.take(4));
            auto codec = static_cast<Codec>(r.u8());
            if (r.take(3) != std::string_view("\0\0\0", 3))
                throw FormatError{"The file is damaged: a chunk header is wrong."};
            uint32_t stored = r.u32(), raw_size = r.u32(), crc = r.u32();
            std::string_view body = r.take(stored);
            if (tag == kChunkEnd) {
                if (stored != 0 || raw_size != 0 || crc != 0 || codec != Codec::None || !r.done())
                    throw FormatError{"The file is damaged: it does not end cleanly."};
                have_end = true;
                continue;
            }
            bool optional = tag[0] >= 'a' && tag[0] <= 'z';
            bool known = tag == kChunkFeatures || tag == kChunkTree || tag == kChunkOperations;
            if (!known) {
                if (optional) continue;
                throw FormatError{"This file holds data (\"" + printable(tag) +
                                  "\") that this version of GoBlocks does not support. Open it with a newer GoBlocks."};
            }
            if (static_cast<uint8_t>(codec) > 2)
                throw FormatError{"A chunk uses a compression method this GoBlocks does not know."};
            std::string data = decompress(codec, body, raw_size);
            if (crc32(data) != crc)
                throw FormatError{"The file is damaged: the " + printable(tag) + " chunk fails its checksum."};
            if (tag == kChunkFeatures) {
                if (have_features) throw FormatError{"The file is damaged: it has two FEAT chunks."};
                read_features(data);
                have_features = true;
            } else if (tag == kChunkOperations) {
                if (have_operations || !have_tree)
                    throw FormatError{"The file is damaged: its OPER chunk is repeated or comes before TREE."};
                read_operations(data);
                have_operations = true;
            } else {
                if (have_tree) throw FormatError{"The file is damaged: it has two TREE chunks."};
                read_tree(data);
                have_tree = true;
            }
        }
        if (!have_end) throw FormatError{"The file ends too early; it is damaged or cut short."};
        if (!have_tree) throw FormatError{"The file holds no instances."};
        if (result_.kind == FileKind::Place &&
            (result_.roots.size() != 1 || !result_.roots[0]->is_a("DataModel")))
            throw FormatError{"This place file does not hold exactly one DataModel."};
        warn_duplicate_services(result_);
        return std::move(result_);
    }

private:
    static std::string printable(std::string_view tag) {
        std::string s;
        for (char c : tag) s += (c >= 0x20 && c < 0x7F) ? c : '?';
        return s;
    }

    void read_features(std::string_view data) {
        ByteReader r(data);
        uint32_t n = r.u32();
        for (uint32_t i = 0; i < n; ++i) {
            std::string f = r.str();
            if (!is_known_feature(f))
                throw FormatError{"This file uses \"" + f + "\", which this version of GoBlocks does not support. "
                                  "Open it with a newer GoBlocks."};
        }
    }

    static InstanceId read_id(ByteReader& r) {
        InstanceId id;
        for (int i = 0; i < 8; ++i) id.hi = (id.hi << 8) | r.u8();
        for (int i = 0; i < 8; ++i) id.lo = (id.lo << 8) | r.u8();
        return id;
    }

    struct Field { std::string name, tag, bytes; };
    struct Pending {
        Instance* inst;
        std::vector<Field> props, attrs;
        std::vector<RawProperty> raws;
    };

    void read_tree(std::string_view data) {
        ByteReader r(data);
        uint32_t count = r.u32();
        std::vector<Instance*>& by_index = by_index_;
        std::vector<int> depth;
        std::vector<Pending> pending;
        // Each record is at least 32 bytes, so a huge count is a damaged file.
        if (count > r.remaining() / 32 + 1) throw FormatError{"The file is damaged: its instance count is wrong."};
        if (count > kMaxFileInstances)
            throw FormatError{"This file holds " + std::to_string(count) + " instances; GoBlocks opens at most " +
                              std::to_string(kMaxFileInstances) + "."};
        NestedRead::count_instances(count);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t parent = r.u32();
            InstanceId id = read_id(r);
            std::string class_name = r.str();
            std::shared_ptr<Instance> inst = create(class_name);
            if (!id.is_null() && by_id_.emplace(id, inst.get()).second) {
                inst->set_id(id);
            } else {
                result_.warnings.push_back("An instance of " + class_name + (id.is_null() ? " has no ID" : " has the same ID as another one") +
                                           "; it was given a new one.");
                by_id_.emplace(inst->id(), inst.get());
            }
            if (parent == kNoParent) {
                result_.roots.push_back(inst);
                depth.push_back(1);
            } else {
                // Parents always come before their children in the file.
                if (parent >= by_index.size()) throw FormatError{"The file is damaged: an instance names a parent that does not exist."};
                if (depth[parent] >= kMaxTreeDepth)
                    throw FormatError{"Instances in this file are nested more than " + std::to_string(kMaxTreeDepth) + " levels deep."};
                inst->set_parent(by_index[parent]);
                depth.push_back(depth[parent] + 1);
            }
            by_index.push_back(inst.get());

            Pending p{inst.get(), {}, {}, {}};
            for (uint32_t n = r.u32(), k = 0; k < n; ++k) { Field f{r.str(), r.str(), r.str()}; p.props.push_back(std::move(f)); }
            for (uint32_t n = r.u32(), k = 0; k < n; ++k) { Field f{r.str(), r.str(), r.str()}; p.attrs.push_back(std::move(f)); }
            for (uint32_t n = r.u32(), k = 0; k < n; ++k) {
                RawProperty raw;
                raw.name = r.str(); raw.type = r.str(); raw.origin = r.str(); raw.data = r.str();
                p.raws.push_back(std::move(raw));
            }
            pending.push_back(std::move(p));
        }
        if (!r.done()) throw FormatError{"The file is damaged: the instance data has extra bytes."};
        // Properties last, so references can point anywhere in the file.
        for (Pending& p : pending) apply(p);
    }

    void read_operations(std::string_view data) {
        ByteReader r(data);
        uint32_t count = r.u32();
        std::unordered_set<uint32_t> seen;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t index = r.u32();
            auto size = read_value(T::Vector3, nullptr, r.take(12));
            auto cframe = read_value(T::CFrame, nullptr, r.take(48));
            std::string sources = r.str();
            if (index >= by_index_.size() || !seen.insert(index).second || !size || !cframe)
                throw FormatError{"The file is damaged: its solid modelling data is wrong."};
            LoadResult nested = NativeBinaryReader().run(sources);
            for (auto& w : nested.warnings) result_.warnings.push_back(std::move(w));
            restore_operation(*by_index_[index], std::move(nested.roots), std::get<Vector3>(*size),
                              std::get<CFrame>(*cframe), result_.warnings);
        }
        if (!r.done()) throw FormatError{"The file is damaged: its solid modelling data has extra bytes."};
    }

    std::shared_ptr<Instance> create(const std::string& class_name) {
        const api::ClassInfo* info = Reflection::get().find_class(class_name);
        if (info && !(info->flags & api::Abstract) && class_name != "UnsupportedInstance")
            return Instance::create(class_name, Access::Engine);
        auto inst = Instance::create("UnsupportedInstance", Access::Engine);
        inst->preserved_data().original_class = class_name;
        return inst;
    }

    void apply(Pending& p) {
        Instance& inst = *p.inst;
        for (Field& f : p.props)
            if (!read_property(inst, f)) inst.preserved_data().properties.push_back({f.name, f.tag, kOriginNativeBinary, std::move(f.bytes)});
        for (Field& f : p.attrs) {
            bool done = false;
            if (auto type = tag_type(f.tag); type && *type != T::Ref) {
                if (auto v = read_value(*type, nullptr, f.bytes)) {
                    try {
                        inst.set_attribute(f.name, *v);
                        done = true;
                    } catch (const PropertyError&) {
                    }
                }
            }
            if (!done) inst.preserved_data().properties.push_back({f.name, f.tag, kOriginNativeBinaryAttribute, std::move(f.bytes)});
        }
        for (RawProperty& raw : p.raws) {
            // Values from a Roblox import are retried, as the XML reader does.
            if (raw.origin == kRobloxXmlOrigin && !is_unsupported_stand_in(inst)) {
                try {
                    XmlNode e = parse_xml(raw.data);
                    RefResolver refs = [this](std::string_view referent) -> std::optional<Instance*> {
                        if (referent == "null") return nullptr;
                        auto id = id_from_referent(referent);
                        if (!id) return std::nullopt;
                        auto it = by_id_.find(*id);
                        if (it == by_id_.end()) return std::nullopt;
                        return it->second;
                    };
                    if (apply_roblox_property(inst, e, refs)) continue;
                } catch (const FormatError&) {
                }
            }
            inst.preserved_data().properties.push_back(std::move(raw));
        }
    }

    bool read_property(Instance& inst, const Field& f) {
        const api::PropInfo* p = Reflection::get().find_property(inst.class_info(), f.name);
        if (!p || (p->flags & api::NoSave) || f.tag != type_tag(p->type)) return false;
        std::optional<Value> v;
        if (p->type == T::Ref) {
            if (f.bytes.size() != 16) return false;
            ByteReader r(f.bytes);
            InstanceId id = read_id(r);
            auto it = by_id_.find(id);
            if (it == by_id_.end()) {
                result_.warnings.push_back(inst.name() + "." + f.name + " points to an instance that is not in the file; it was left empty.");
                return true;  // the reference is dropped, as in XML: the target is gone
            }
            v = InstanceRef{it->second};
        } else {
            v = read_value(p->type, p->type_arg, f.bytes);
        }
        if (!v) return false;
        try {
            inst.set(f.name, std::move(*v), Access::Engine);
            return true;
        } catch (const PropertyError&) {
            return false;
        }
    }

    LoadResult result_;
    std::unordered_map<InstanceId, Instance*, InstanceIdHash> by_id_;
    std::vector<Instance*> by_index_;  // TREE order, for the OPER chunk
};

}  // namespace

bool looks_like_native_binary(std::string_view bytes) { return bytes.substr(0, kNativeBinaryMagic.size()) == kNativeBinaryMagic; }

std::string write_native_binary(std::span<Instance* const> roots, FileKind kind, std::vector<std::string>* warnings,
                                Codec codec) {
    return NativeBinaryWriter(kind, warnings).run(roots, codec);
}

LoadResult read_native_binary(std::string_view bytes) { return NativeBinaryReader().run(bytes); }

}  // namespace goblocks::formats
