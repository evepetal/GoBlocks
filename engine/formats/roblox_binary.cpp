#include "roblox_binary.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

#include "base64.hpp"
#include "binary_io.hpp"
#include "compression.hpp"
#include "format_error.hpp"
#include "roblox_xml.hpp"
#include "value_text.hpp"
#include "xml.hpp"

namespace goblocks::formats {
namespace {

constexpr std::string_view kRobloxBinaryMagic{"<roblox!\x89\xff\r\n\x1a\n", 14};
constexpr std::string_view kZstdMagic{"\x28\xb5\x2f\xfd", 4};

// Type IDs used in PROP chunks.
enum TypeId : uint8_t {
    kString = 0x01, kBool = 0x02, kInt32 = 0x03, kFloat32 = 0x04, kFloat64 = 0x05,
    kUDim = 0x06, kUDim2 = 0x07, kRay = 0x08, kFaces = 0x09, kAxes = 0x0a,
    kBrickColor = 0x0b, kColor3 = 0x0c, kVector2 = 0x0d, kVector3 = 0x0e,
    kCFrame = 0x10, kEnum = 0x12, kRef = 0x13, kVector3int16 = 0x14,
    kNumberSequence = 0x15, kColorSequence = 0x16, kNumberRange = 0x17, kRect = 0x18,
    kPhysicalProperties = 0x19, kColor3uint8 = 0x1a, kInt64 = 0x1b, kSharedString = 0x1c,
    kBytecode = 0x1d, kOptionalCFrame = 0x1e, kUniqueId = 0x1f, kFont = 0x20,
    kSecurityCapabilities = 0x21, kContent = 0x22, kAssetContentMap = 0x23,
};

// Strings Roblox stores as opaque blobs; XML files write these as Base64
// <BinaryString>, so they are kept in that form for later versions to read.
bool is_blob_property(std::string_view name) {
    static const char* const kBlobs[] = {"AttributesSerialize", "Tags", "SmoothGrid", "PhysicsGrid",
                                         "MaterialColors", "PhysicalConfigData", "MeshData", "ChildData",
                                         "InitialPoseData", "ModelMeshData", "LODData", "PhysicsData"};
    for (const char* b : kBlobs)
        if (name == b) return true;
    return false;
}

// ---------------------------------------------------------------- columns

// A PROP chunk's values: a column with one entry per instance of the class,
// often stored "interleaved" (all first bytes, then all second bytes, ...)
// so that similar bytes sit together and compress well.
class RobloxColumn {
public:
    RobloxColumn(ByteReader& r, size_t count) : r_(r), n_(count) {}

    // The column's values put back in rows of `width` bytes each.
    std::string rows(size_t width) {
        if (n_ != 0 && width > r_.remaining() / n_) throw FormatError{"The file ends too early; it is damaged or cut short."};
        std::string_view bytes = r_.take(n_ * width);
        std::string out(n_ * width, '\0');
        for (size_t b = 0; b < width; ++b)
            for (size_t i = 0; i < n_; ++i) out[i * width + b] = bytes[b * n_ + i];
        return out;
    }

    // `width`-byte big-endian numbers (width up to 8), interleaved.
    std::vector<uint64_t> interleaved(size_t width) {
        std::string bytes = rows(width);
        std::vector<uint64_t> out(n_, 0);
        for (size_t i = 0; i < n_; ++i)
            for (size_t b = 0; b < width; ++b) out[i] = (out[i] << 8) | static_cast<uint8_t>(bytes[i * width + b]);
        return out;
    }

    // Zigzag-coded signed numbers: 0, -1, 1, -2, ... stored as 0, 1, 2, 3.
    std::vector<int64_t> ints(size_t width) {
        std::vector<int64_t> out;
        for (uint64_t v : interleaved(width)) out.push_back(static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1));
        return out;
    }

    // Roblox floats put the sign bit last; move it back to the front.
    std::vector<float> floats() {
        std::vector<float> out;
        for (uint64_t v : interleaved(4)) {
            auto b = static_cast<uint32_t>(v);
            uint32_t ieee = (b >> 1) | (b << 31);
            float f;
            std::memcpy(&f, &ieee, 4);
            out.push_back(f);
        }
        return out;
    }

    // Referents are stored as differences from the one before.
    std::vector<int32_t> referents() {
        std::vector<int32_t> out;
        int64_t last = 0;
        for (int64_t d : ints(4)) {
            last = static_cast<int32_t>(static_cast<uint32_t>(last) + static_cast<uint32_t>(d));
            out.push_back(static_cast<int32_t>(last));
        }
        return out;
    }

    size_t size() const { return n_; }

private:
    ByteReader& r_;
    size_t n_;
};

// ---------------------------------------------------------------- elements

XmlNode element(std::string tag, const std::string& name) {
    XmlNode e;
    e.name = std::move(tag);
    e.set_attribute("name", name);
    return e;
}

// A 32-bit float written as the double it equals exactly. The shortest
// float spelling ("196.2") would read back as a slightly different double,
// so the importer would see a value the file never held.
std::string float_text(float v) { return format_number(static_cast<double>(v)); }

void add(XmlNode& parent, std::string child, std::string text) { parent.add_child(std::move(child)).text = std::move(text); }
void add(XmlNode& parent, std::string child, float v) { add(parent, std::move(child), float_text(v)); }

std::string floats_text(ByteReader& r, size_t n) {
    std::string out;
    for (size_t i = 0; i < n; ++i) out += float_text(r.f32()) + " ";
    return out;
}

void cframe_children(XmlNode& e, const Vector3& pos, const std::array<float, 9>& rot) {
    static const char* const kRot[] = {"R00", "R01", "R02", "R10", "R11", "R12", "R20", "R21", "R22"};
    add(e, "X", pos.x);
    add(e, "Y", pos.y);
    add(e, "Z", pos.z);
    for (size_t i = 0; i < 9; ++i) add(e, kRot[i], rot[i]);
}

// A rotation stored as one ID byte: the X and Y columns of the matrix are
// each one of the six axis directions (+X +Y +Z -X -Y -Z), and Z is their
// cross product.
std::optional<std::array<float, 9>> special_rotation(uint8_t id) {
    if (id < 1) return std::nullopt;
    int xn = (id - 1) / 6, yn = (id - 1) % 6;
    if (xn >= 6 || xn % 3 == yn % 3) return std::nullopt;
    auto axis = [](int n) {
        std::array<float, 3> v{0, 0, 0};
        v[static_cast<size_t>(n % 3)] = n < 3 ? 1.f : -1.f;
        return v;
    };
    auto x = axis(xn), y = axis(yn);
    std::array<float, 3> z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    // Row-major R00..R22 with the axes as columns.
    return std::array<float, 9>{x[0], y[0], z[0], x[1], y[1], z[1], x[2], y[2], z[2]};
}

// ---------------------------------------------------------------- reader

struct RobloxClassChunk {
    std::string name;
    std::vector<int32_t> referents;
};

class RobloxBinaryReader {
public:
    explicit RobloxBinaryReader(FileKind kind) : kind_(kind) {}

    LoadResult run(std::string_view bytes) {
        if (!looks_like_roblox_binary(bytes)) throw FormatError{"This is not a Roblox binary file."};
        ByteReader r(bytes);
        r.take(kRobloxBinaryMagic.size());
        uint16_t version = r.u16();
        if (version != 0) throw FormatError{"This Roblox binary file uses format version " + std::to_string(version) +
                                            ", which GoBlocks cannot read."};
        r.u32();  // class count: recomputed from the INST chunks
        r.u32();  // instance count: likewise
        r.take(8);

        root_.name = "roblox";
        root_.set_attribute("version", "4");
        bool ended = false;
        while (!r.done() && !ended) {
            std::string tag(r.take(4));
            uint32_t stored = r.u32(), raw_size = r.u32();
            r.u32();  // reserved
            std::string data;
            if (stored == 0) {
                data = std::string(r.take(raw_size));
            } else {
                std::string_view body = r.take(stored);
                Codec codec = body.substr(0, 4) == kZstdMagic ? Codec::Zstd : Codec::Lz4;
                data = decompress(codec, body, raw_size);
            }
            if (tag == std::string_view("INST", 4)) read_inst(data);
            else if (tag == std::string_view("PROP", 4)) read_prop(data);
            else if (tag == std::string_view("PRNT", 4)) read_prnt(data);
            else if (tag == std::string_view("SSTR", 4)) read_sstr(data);
            else if (tag == std::string_view("END\0", 4)) ended = true;
            else if (tag != std::string_view("META", 4) && tag != std::string_view("SIGN", 4))
                notes_.push_back("Skipped a part of the file GoBlocks does not know (\"" + printable(tag) + "\").");
        }
        if (!ended) throw FormatError{"The file ends too early; it is damaged or cut short."};
        build_tree();
        root_.children.push_back(std::move(shared_strings_));

        LoadResult result = import_roblox_document(root_, kind_);
        for (const auto& [what, n] : skipped_)
            result.import_report->notes.push_back("Left out " + what + (n > 1 ? " on " + std::to_string(n) + " instances" : "") +
                                                  ": GoBlocks cannot read that kind of value yet.");
        for (auto& n : notes_) result.import_report->notes.push_back(std::move(n));
        for (auto& w : warnings_) result.warnings.push_back(std::move(w));
        return result;
    }

private:
    static std::string printable(std::string_view tag) {
        std::string s;
        for (char c : tag) s += (c >= 0x20 && c < 0x7F) ? c : '?';
        return s;
    }

    void read_inst(std::string_view data) {
        ByteReader r(data);
        uint32_t class_id = r.u32();
        RobloxClassChunk c;
        c.name = r.str();
        r.u8();  // service flag: GoBlocks finds services by class
        uint32_t count = r.u32();
        if (count > kMaxFileInstances - order_.size())
            throw FormatError{"This file holds more than " + std::to_string(kMaxFileInstances) +
                              " instances, which is more than GoBlocks opens."};
        c.referents = RobloxColumn(r, count).referents();
        for (int32_t ref : c.referents) {
            if (items_.count(ref)) throw FormatError{"The file is damaged: two instances share one referent."};
            XmlNode& item = items_[ref];
            item.name = "Item";
            item.set_attribute("class", c.name);
            item.set_attribute("referent", referent_text(ref));
            item.add_child("Properties");
            order_.push_back(ref);
        }
        if (!classes_.emplace(class_id, std::move(c)).second)
            throw FormatError{"The file is damaged: two INST chunks share a class ID."};
    }

    // Each instance gets a fresh permanent ID, written the way Studio
    // writes XML referents so the XML importer keeps it.
    const std::string& referent_text(int32_t ref) {
        auto it = referent_names_.find(ref);
        if (it != referent_names_.end()) return it->second;
        return referent_names_.emplace(ref, "RBX" + InstanceId::generate().to_string()).first->second;
    }

    void read_sstr(std::string_view data) {
        ByteReader r(data);
        r.u32();  // version
        uint32_t count = r.u32();
        shared_strings_.name = "SharedStrings";
        for (uint32_t i = 0; i < count; ++i) {
            r.take(16);  // MD5: not needed, the index is the key
            XmlNode& s = shared_strings_.add_child("SharedString");
            s.set_attribute("md5", "sstr" + std::to_string(i));
            s.text = base64_encode(r.str());
        }
        shared_count_ = count;
    }

    void read_prnt(std::string_view data) {
        ByteReader r(data);
        if (r.u8() != 0) throw FormatError{"The file's parent table uses a version GoBlocks cannot read."};
        uint32_t count = r.u32();
        std::vector<int32_t> children = RobloxColumn(r, count).referents();
        std::vector<int32_t> parents = RobloxColumn(r, count).referents();
        for (size_t i = 0; i < count; ++i) links_.emplace_back(children[i], parents[i]);
    }

    void read_prop(std::string_view data) {
        ByteReader r(data);
        uint32_t class_id = r.u32();
        std::string name = r.str();
        uint8_t type = r.u8();
        auto cls = classes_.find(class_id);
        if (cls == classes_.end()) throw FormatError{"The file is damaged: a property names a class it never defined."};
        const std::vector<int32_t>& refs = cls->second.referents;
        std::vector<XmlNode> values = decode(r, type, name, refs.size());
        if (values.empty() && !refs.empty()) {
            skipped_[cls->second.name + "." + name] += static_cast<int>(refs.size());
            return;
        }
        for (size_t i = 0; i < refs.size(); ++i) {
            XmlNode& item = items_[refs[i]];
            item.children[0].children.push_back(std::move(values[i]));
        }
    }

    // One property column as XML value elements, in Roblox XML form. Empty
    // for a type GoBlocks cannot read.
    std::vector<XmlNode> decode(ByteReader& r, uint8_t type, const std::string& name, size_t n) {
        std::vector<XmlNode> out;
        RobloxColumn col(r, n);
        auto each = [&](const std::string& tag, auto&& fill) {
            for (size_t i = 0; i < n; ++i) {
                XmlNode e = element(tag, name);
                fill(e, i);
                out.push_back(std::move(e));
            }
        };
        switch (type) {
            case kString:
            case kBytecode: {
                for (size_t i = 0; i < n; ++i) {
                    std::string s = r.str();
                    bool blob = type == kBytecode || is_blob_property(name) || !xml_safe(s);
                    XmlNode e = element(type == kBytecode ? "Bytecode" : blob ? "BinaryString" : "string", name);
                    e.text = blob ? base64_encode(s) : std::move(s);
                    out.push_back(std::move(e));
                }
                break;
            }
            case kBool:
                each("bool", [&](XmlNode& e, size_t) { e.text = r.u8() ? "true" : "false"; });
                break;
            case kInt32: {
                auto v = col.ints(4);
                each("int", [&](XmlNode& e, size_t i) { e.text = std::to_string(static_cast<int32_t>(v[i])); });
                break;
            }
            case kInt64: {
                auto v = col.ints(8);
                each("int64", [&](XmlNode& e, size_t i) { e.text = std::to_string(v[i]); });
                break;
            }
            case kSecurityCapabilities: {  // a 64-bit mask, stored like Int64
                auto v = col.ints(8);
                each("SecurityCapabilities", [&](XmlNode& e, size_t i) { e.text = std::to_string(static_cast<uint64_t>(v[i])); });
                break;
            }
            case kFloat32: {
                auto v = col.floats();
                each("float", [&](XmlNode& e, size_t i) { e.text = float_text(v[i]); });
                break;
            }
            case kFloat64:
                each("double", [&](XmlNode& e, size_t) { e.text = format_number(r.f64()); });
                break;
            case kUDim: {
                auto s = col.floats();
                auto o = col.ints(4);
                each("UDim", [&](XmlNode& e, size_t i) {
                    add(e, "S", s[i]);
                    add(e, "O", std::to_string(static_cast<int32_t>(o[i])));
                });
                break;
            }
            case kUDim2: {
                auto xs = col.floats(), ys = col.floats();
                auto xo = col.ints(4), yo = col.ints(4);
                each("UDim2", [&](XmlNode& e, size_t i) {
                    add(e, "XS", xs[i]);
                    add(e, "XO", std::to_string(static_cast<int32_t>(xo[i])));
                    add(e, "YS", ys[i]);
                    add(e, "YO", std::to_string(static_cast<int32_t>(yo[i])));
                });
                break;
            }
            case kRay:
                each("Ray", [&](XmlNode& e, size_t) {
                    for (const char* part : {"origin", "direction"}) {
                        XmlNode& v = e.add_child(part);
                        float x = r.f32(), y = r.f32(), z = r.f32();
                        add(v, "X", x);
                        add(v, "Y", y);
                        add(v, "Z", z);
                    }
                });
                break;
            case kFaces:
                each("Faces", [&](XmlNode& e, size_t) { add(e, "faces", std::to_string(r.u8())); });
                break;
            case kAxes:
                each("Axes", [&](XmlNode& e, size_t) { add(e, "axes", std::to_string(r.u8())); });
                break;
            case kBrickColor: {
                auto v = col.interleaved(4);
                each("int", [&](XmlNode& e, size_t i) { e.text = std::to_string(static_cast<int32_t>(v[i])); });
                break;
            }
            case kColor3: {
                auto cr = col.floats(), cg = col.floats(), cb = col.floats();
                each("Color3", [&](XmlNode& e, size_t i) {
                    add(e, "R", cr[i]);
                    add(e, "G", cg[i]);
                    add(e, "B", cb[i]);
                });
                break;
            }
            case kVector2: {
                auto x = col.floats(), y = col.floats();
                each("Vector2", [&](XmlNode& e, size_t i) {
                    add(e, "X", x[i]);
                    add(e, "Y", y[i]);
                });
                break;
            }
            case kVector3: {
                auto x = col.floats(), y = col.floats(), z = col.floats();
                each("Vector3", [&](XmlNode& e, size_t i) {
                    add(e, "X", x[i]);
                    add(e, "Y", y[i]);
                    add(e, "Z", z[i]);
                });
                break;
            }
            case kCFrame:
                out = cframes(r, col, name, "CoordinateFrame");
                break;
            case kOptionalCFrame: {
                if (r.u8() != kCFrame) throw FormatError{"The file is damaged: an optional CFrame column is malformed."};
                std::vector<XmlNode> frames = cframes(r, col, name, "CFrame");
                if (r.u8() != kBool) throw FormatError{"The file is damaged: an optional CFrame column is malformed."};
                each("OptionalCoordinateFrame", [&](XmlNode& e, size_t i) {
                    if (r.u8()) {
                        frames[i].attributes.clear();
                        e.children.push_back(std::move(frames[i]));
                    }
                });
                break;
            }
            case kEnum: {
                auto v = col.interleaved(4);
                each("token", [&](XmlNode& e, size_t i) { e.text = std::to_string(v[i]); });
                break;
            }
            case kRef: {
                auto v = col.referents();
                each("Ref", [&](XmlNode& e, size_t i) { e.text = ref_text(v[i]); });
                break;
            }
            case kVector3int16:
                each("Vector3int16", [&](XmlNode& e, size_t) {
                    for (const char* axis : {"X", "Y", "Z"}) add(e, axis, std::to_string(static_cast<int16_t>(r.u16())));
                });
                break;
            case kNumberSequence:
                each("NumberSequence", [&](XmlNode& e, size_t) { e.text = floats_text(r, keypoints(r, 12) * 3); });
                break;
            case kColorSequence:
                each("ColorSequence", [&](XmlNode& e, size_t) { e.text = floats_text(r, keypoints(r, 20) * 5); });
                break;
            case kNumberRange:
                each("NumberRange", [&](XmlNode& e, size_t) { e.text = floats_text(r, 2); });
                break;
            case kRect: {
                auto x0 = col.floats(), y0 = col.floats(), x1 = col.floats(), y1 = col.floats();
                each("Rect2D", [&](XmlNode& e, size_t i) {
                    XmlNode& mn = e.add_child("min");
                    add(mn, "X", x0[i]);
                    add(mn, "Y", y0[i]);
                    XmlNode& mx = e.add_child("max");
                    add(mx, "X", x1[i]);
                    add(mx, "Y", y1[i]);
                });
                break;
            }
            case kPhysicalProperties:
                each("PhysicalProperties", [&](XmlNode& e, size_t) {
                    uint8_t flags = r.u8();
                    add(e, "CustomPhysics", (flags & 1) ? "true" : "false");
                    if (!(flags & 1)) return;
                    for (const char* f : {"Density", "Friction", "Elasticity", "FrictionWeight", "ElasticityWeight"}) add(e, f, r.f32());
                    if (flags & 2) add(e, "AcousticAbsorption", r.f32());
                });
                break;
            case kColor3uint8: {
                if (n != 0 && 3 > r.remaining() / n) throw FormatError{"The file ends too early; it is damaged or cut short."};
                std::string_view rgb = r.take(n * 3);
                each("Color3uint8", [&](XmlNode& e, size_t i) {
                    uint32_t v = 0xFF000000u | static_cast<uint32_t>(static_cast<uint8_t>(rgb[i])) << 16 |
                                 static_cast<uint32_t>(static_cast<uint8_t>(rgb[n + i])) << 8 |
                                 static_cast<uint8_t>(rgb[2 * n + i]);
                    e.text = std::to_string(v);
                });
                break;
            }
            case kSharedString: {
                auto v = col.interleaved(4);
                each("SharedString", [&](XmlNode& e, size_t i) {
                    if (v[i] >= shared_count_) throw FormatError{"The file is damaged: a value names a shared string it does not hold."};
                    e.text = "sstr" + std::to_string(v[i]);
                });
                break;
            }
            case kUniqueId: {
                // Kept for completeness only; GoBlocks has its own IDs. The
                // binary form is index, time, random; XML writes random,
                // time, index as hex, with random rotated left by one bit.
                std::string rows = col.rows(16);
                each("UniqueId", [&](XmlNode& e, size_t i) {
                    ByteReader v(std::string_view(rows).substr(i * 16, 16));
                    uint64_t index = be(v.take(4)), time = be(v.take(4)), random = be(v.take(8));
                    random = (random << 1) | (random >> 63);
                    char buf[40];
                    std::snprintf(buf, sizeof buf, "%016llx%08llx%08llx", static_cast<unsigned long long>(random),
                                  static_cast<unsigned long long>(time), static_cast<unsigned long long>(index));
                    e.text = buf;
                });
                break;
            }
            case kFont:
                each("Font", [&](XmlNode& e, size_t) {
                    std::string family = r.str();
                    uint16_t weight = r.u16();
                    uint8_t style = r.u8();
                    std::string cached = r.str();
                    e.add_child("Family").add_child("url").text = std::move(family);
                    add(e, "Weight", std::to_string(weight));
                    add(e, "Style", style == 1 ? "Italic" : style == 0 ? "Normal" : std::to_string(style));
                    if (!cached.empty()) e.add_child("CachedFaceId").add_child("url").text = std::move(cached);
                });
                break;
            case kContent:
                out = contents(r, col, name);
                break;
            case kAssetContentMap:
                each("AssetContentMap", [&](XmlNode& e, size_t) { e.text = asset_content_map(r, name); });
                break;
            default:
                return {};  // unknown layout: the rest of this chunk cannot be read
        }
        if (!r.done()) throw FormatError{"The file is damaged: the values of " + name + " do not fill their chunk."};
        return out;
    }

    // Keypoint count with a sanity check against the bytes left.
    static size_t keypoints(ByteReader& r, size_t bytes_each) {
        uint32_t k = r.u32();
        if (k > r.remaining() / bytes_each) throw FormatError{"The file ends too early; it is damaged or cut short."};
        return k;
    }

    std::vector<XmlNode> cframes(ByteReader& r, RobloxColumn& col, const std::string& name, const char* tag) {
        std::vector<std::array<float, 9>> rots;
        for (size_t i = 0; i < col.size(); ++i) {
            uint8_t id = r.u8();
            if (id == 0) {
                std::array<float, 9> m;
                for (float& f : m) f = r.f32();
                rots.push_back(m);
            } else if (auto m = special_rotation(id)) {
                rots.push_back(*m);
            } else {
                throw FormatError{"The file is damaged: a CFrame has an unknown rotation code."};
            }
        }
        auto x = col.floats(), y = col.floats(), z = col.floats();
        std::vector<XmlNode> out;
        for (size_t i = 0; i < col.size(); ++i) {
            XmlNode e = element(tag, name);
            cframe_children(e, {x[i], y[i], z[i]}, rots[i]);
            out.push_back(std::move(e));
        }
        return out;
    }

    static uint64_t be(std::string_view b) {
        uint64_t v = 0;
        for (char c : b) v = (v << 8) | static_cast<uint8_t>(c);
        return v;
    }

    std::vector<XmlNode> contents(ByteReader& r, RobloxColumn& col, const std::string& name) {
        auto kinds = col.ints(4);  // None 0, Uri 1, Object 2
        auto count = [&](size_t bytes_each) {
            uint32_t k = r.u32();
            if (k > r.remaining() / bytes_each) throw FormatError{"The file ends too early; it is damaged or cut short."};
            return k;
        };
        std::vector<std::string> uris;
        for (uint32_t k = count(4), i = 0; i < k; ++i) uris.push_back(r.str());
        uint32_t objects = count(4);
        std::vector<int32_t> object_refs = RobloxColumn(r, objects).referents();
        uint32_t external = count(4);
        RobloxColumn(r, external).referents();  // only meaningful inside one Studio session
        std::vector<XmlNode> out;
        size_t next_uri = 0, next_object = 0;
        for (int64_t kind : kinds) {
            XmlNode e = element("Content", name);
            if (kind == 1 && next_uri < uris.size()) e.add_child("uri").text = uris[next_uri++];
            else if (kind == 2 && next_object < object_refs.size()) e.add_child("Ref").text = ref_text(object_refs[next_object++]);
            else if (kind == 0) e.add_child("null");
            else throw FormatError{"The file is damaged: a Content value is malformed."};
            out.push_back(std::move(e));
        }
        return out;
    }

    // XML has no form for a bundle asset ID, so such a value keeps its
    // entries only (and says so).
    std::string asset_content_map(ByteReader& r, const std::string& name) {
        uint8_t flags = r.u8();
        if (flags & 1) {
            std::string bundle = r.str();
            if (bundle != "0") notes_.push_back(name + " refers to uploaded asset " + bundle + ", which GoBlocks cannot fetch.");
        }
        std::string json = "[";
        if (flags & 2) {
            int64_t n = r.i64();
            if (n < 0 || static_cast<uint64_t>(n) > r.remaining() / 8) throw FormatError{"The file ends too early; it is damaged or cut short."};
            for (int64_t i = 0; i < n; ++i) {
                std::string key = r.str(), data = r.str();
                if (i) json += ',';
                json += "{\"key\":\"" + json_escape(key) + "\",\"data\":\"" + base64_encode(data) + "\"}";
            }
        }
        return json + "]";
    }

    static std::string json_escape(std::string_view s) {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') out += '\\';
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += c;
            }
        }
        return out;
    }

    std::string ref_text(int32_t ref) {
        if (ref == -1) return "null";
        if (!items_.count(ref)) return "RBXmissing" + std::to_string(ref);  // unresolved: kept raw
        return referent_text(ref);
    }

    // Puts every Item under its parent. PRNT lists child-parent pairs;
    // instances it leaves out sit at the top, as do children of unknown
    // parents (with a warning).
    void build_tree() {
        std::unordered_map<int32_t, std::vector<int32_t>> kids;
        std::unordered_map<int32_t, int32_t> parent_of;
        for (auto [child, parent] : links_) {
            if (!items_.count(child)) throw FormatError{"The file is damaged: its parent table names an instance it does not hold."};
            if (!parent_of.emplace(child, parent).second) throw FormatError{"The file is damaged: an instance has two parents."};
        }
        // Children, top-level ones included, in PRNT order: Studio writes
        // siblings in the order it shows them.
        std::vector<int32_t> tops;
        for (auto [child, parent] : links_) {
            if (parent != -1 && !items_.count(parent)) {
                warnings_.push_back("An instance's parent is missing from the file; it was placed at the top.");
                parent = -1;
            }
            if (parent == -1) tops.push_back(child);
            else kids[parent].push_back(child);
        }
        for (int32_t ref : order_)
            if (!parent_of.count(ref)) tops.push_back(ref);

        // Post-order walk with an explicit stack: children are complete
        // before they move into their parent. Anything not reached lies on
        // a parent loop, which only a damaged file has.
        size_t placed = 0;
        for (int32_t top : tops) {
            std::vector<std::pair<int32_t, size_t>> stack{{top, 0}};
            while (!stack.empty()) {
                auto& [ref, next] = stack.back();
                std::vector<int32_t>& list = kids[ref];
                if (next < list.size()) {
                    // Deeper than any file GoBlocks opens; stop before the
                    // document gets too deep to handle safely.
                    if (stack.size() >= static_cast<size_t>(kMaxTreeDepth) + 1)
                        throw FormatError{"Instances in this file are nested more than " + std::to_string(kMaxTreeDepth) +
                                          " levels deep, which GoBlocks cannot open."};
                    int32_t child = list[next++];
                    stack.emplace_back(child, 0);
                    continue;
                }
                XmlNode node = std::move(items_[ref]);
                stack.pop_back();
                ++placed;
                if (stack.empty()) root_.children.push_back(std::move(node));
                else items_[stack.back().first].children.push_back(std::move(node));
            }
        }
        if (placed != order_.size()) throw FormatError{"The file is damaged: its instances are parented in a loop."};
    }

    FileKind kind_;
    XmlNode root_;
    XmlNode shared_strings_;
    uint32_t shared_count_ = 0;
    std::map<uint32_t, RobloxClassChunk> classes_;
    std::unordered_map<int32_t, XmlNode> items_;
    std::unordered_map<int32_t, std::string> referent_names_;
    std::vector<int32_t> order_;
    std::vector<std::pair<int32_t, int32_t>> links_;
    std::map<std::string, int> skipped_;
    std::vector<std::string> notes_;
    std::vector<std::string> warnings_;
};

}  // namespace

bool looks_like_roblox_binary(std::string_view bytes) { return bytes.substr(0, kRobloxBinaryMagic.size()) == kRobloxBinaryMagic; }

LoadResult import_roblox_binary(std::string_view bytes, FileKind kind) { return RobloxBinaryReader(kind).run(bytes); }

}  // namespace goblocks::formats
