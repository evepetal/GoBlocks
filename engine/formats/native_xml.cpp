#include "native_xml.hpp"

#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "base64.hpp"
#include "format_error.hpp"
#include "native_common.hpp"
#include "operations.hpp"
#include "roblox_xml.hpp"
#include "value_text.hpp"

namespace goblocks::formats {
namespace {

constexpr const char* kAttributes = kFeatureAttributes;
constexpr const char* kRobloxRaw = kFeatureRobloxRaw;
constexpr const char* kNativeOrigin = kOriginNativeXml;
constexpr const char* kNativeAttributeOrigin = kOriginNativeXmlAttribute;

// ---------------------------------------------------------------- writing

class NativeXmlWriter {
public:
    NativeXmlWriter(FileKind kind, std::vector<std::string>* warnings) : kind_(kind), warnings_(warnings) {}

    std::string run(std::span<Instance* const> roots) { return write_xml(document(roots)); }

    // The whole <goblocks> element. Also used for an operation's sources,
    // which nest as a model of their own.
    XmlNode document(std::span<Instance* const> roots) {
        if (kind_ == FileKind::Place && (roots.size() != 1 || !roots[0]->is_a("DataModel")))
            throw FormatError{"A place file holds exactly one DataModel."};
        // IDs first, so references can be written in any order.
        for (Instance* r : roots) number(*r);

        XmlNode doc;
        doc.name = "goblocks";
        doc.set_attribute("version", std::to_string(kNativeXmlVersion));
        doc.set_attribute("kind", kind_ == FileKind::Place ? "place" : "model");
        for (Instance* r : roots)
            if (saved(*r)) doc.children.push_back(tree(*r));

        std::string features;
        for (const char* f : kKnownFeatures)
            if (used_.count(f)) features += (features.empty() ? "" : " ") + std::string(f);
        if (!features.empty()) doc.set_attribute("features", features);
        return doc;
    }

private:
    static bool saved(const Instance& inst) { return is_saved(inst); }

    // Gives every saved instance a file-unique ID, in tree order. Walks
    // with an explicit stack (as do the other tree walks in this module)
    // so a deep tree costs heap, not call stack.
    void number(Instance& root) {
        std::vector<std::pair<Instance*, int>> stack{{&root, 1}};
        while (!stack.empty()) {
            auto [inst, depth] = stack.back();
            stack.pop_back();
            if (!saved(*inst)) continue;
            if (depth > kMaxTreeDepth)
                throw FormatError{inst->name() + " is nested more than " + std::to_string(kMaxTreeDepth) +
                                  " levels deep. GoBlocks cannot save trees that deep; move it nearer the top."};
            if (!ids_.insert(inst->id()).second) {
                inst->set_id(InstanceId::generate());
                ids_.insert(inst->id());
            }
            in_file_.insert(inst);
            const auto& children = inst->children();
            for (auto it = children.rbegin(); it != children.rend(); ++it) stack.emplace_back(it->get(), depth + 1);
        }
    }

    // The <Item> elements for an instance and everything saved below it.
    XmlNode tree(Instance& root) {
        struct Frame {
            Instance* inst;
            XmlNode node;
            size_t next_child;
        };
        std::vector<Frame> stack;
        stack.push_back({&root, item(root), 0});
        while (true) {
            Frame& f = stack.back();
            const auto& children = f.inst->children();
            while (f.next_child < children.size() && !saved(*children[f.next_child])) ++f.next_child;
            if (f.next_child < children.size()) {
                Instance* c = children[f.next_child++].get();
                XmlNode node = item(*c);
                stack.push_back({c, std::move(node), 0});
                continue;
            }
            XmlNode done = std::move(f.node);
            stack.pop_back();
            if (stack.empty()) return done;
            stack.back().node.children.push_back(std::move(done));
        }
    }

    void warn(std::string w) {
        if (warnings_) warnings_->push_back(std::move(w));
    }

    // One <Item> with its properties and attributes, without children.
    XmlNode item(Instance& inst) {
        XmlNode node;
        node.name = "Item";
        node.set_attribute("class", saved_class_name(inst));
        node.set_attribute("id", inst.id().to_string());

        XmlNode& props = node.add_child("Properties");
        for (const api::PropInfo* p : inst.modified_properties()) {
            Value v = inst.get(p->name, Access::Engine);
            if (p->type == api::ValueType::Ref) {
                XmlNode ref;
                ref.name = "Ref";
                ref.set_attribute("name", p->name);
                ref.text = ref_text(inst, *p, std::get<InstanceRef>(v));
                // Every reference starts empty, so an empty one is left out
                // like any other default (keeps a resave byte-identical).
                if (ref.text != "null") props.children.push_back(std::move(ref));
            } else {
                props.children.push_back(encode_property(*p, v));
            }
        }
        std::vector<const RawProperty*> attribute_raws;
        if (const PreservedData* kept = inst.preserved()) {
            for (const RawProperty& raw : kept->properties) {
                if (raw.origin == kNativeAttributeOrigin) attribute_raws.push_back(&raw);
                else props.children.push_back(raw_element(raw));
            }
        }

        if (!inst.attributes().empty() || !attribute_raws.empty()) {
            used_.insert(kAttributes);
            XmlNode& attrs = node.add_child("Attributes");
            for (const auto& [name, value] : inst.attributes()) attrs.children.push_back(encode_attribute(name, value));
            for (const RawProperty* raw : attribute_raws) {
                if (auto e = kept_element(*raw)) attrs.children.push_back(std::move(*e));
                else attrs.children.push_back(generic_raw(*raw));
            }
        }

        // A union, intersection or negated part: what it was made from.
        if (auto op = saved_operation(inst)) {
            used_.insert(kFeatureOperations);
            XmlNode& block = node.add_child("Operation");
            block.children.push_back(encode_attribute("OriginalSize", op->original_size));
            block.children.push_back(encode_attribute("OriginalCFrame", op->original_cframe));
            NativeXmlWriter sources(FileKind::Model, warnings_);
            XmlNode nested = sources.document(op->sources);
            for (XmlNode& item : nested.children) block.children.push_back(std::move(item));
            used_.insert(sources.used_.begin(), sources.used_.end());
        }

        return node;
    }

    std::string ref_text(const Instance& owner, const api::PropInfo& p, const InstanceRef& ref) {
        Instance* target = ref.get();
        if (!target) return "null";
        if (!in_file_.count(target)) {
            warn(owner.name() + "." + p.name + " points to " + target->name() +
                 ", which is not in the file; it was saved as empty.");
            return "null";
        }
        return target->id().to_string();
    }

    // A kept value goes back out exactly as it came in. Values read from a
    // native file are ordinary property elements; values from a Roblox file
    // are wrapped so the reader knows to convert them the Roblox way.
    XmlNode raw_element(const RawProperty& raw) {
        if (raw.origin == kNativeOrigin) {
            if (auto e = kept_element(raw)) return std::move(*e);
        } else if (raw.origin == kRobloxXmlOrigin) {
            if (auto e = kept_element(raw)) {
                used_.insert(kRobloxRaw);
                XmlNode wrap;
                wrap.name = "Raw";
                wrap.set_attribute("origin", raw.origin);
                wrap.children.push_back(std::move(*e));
                return wrap;
            }
        }
        return generic_raw(raw);
    }

    // A kept value from an XML origin holds one element's text. Checked
    // here rather than trusted, because one damaged value must never make
    // the whole place unsaveable.
    std::optional<XmlNode> kept_element(const RawProperty& raw) {
        try {
            return parse_xml(raw.data);
        } catch (const FormatError&) {
            warn("The kept value " + raw.name + " was not valid XML; it was saved as raw bytes.");
            return std::nullopt;
        }
    }

    // Any kept value as plain bytes: always writable, read back unchanged.
    static XmlNode generic_raw(const RawProperty& raw) {
        XmlNode wrap;
        wrap.name = "Raw";
        wrap.set_attribute("origin", raw.origin.empty() ? std::string("unknown") : raw.origin);
        wrap.set_attribute("name", raw.name);
        wrap.set_attribute("type", raw.type);
        wrap.set_attribute("encoding", "base64");
        wrap.text = base64_encode(raw.data);
        return wrap;
    }

    FileKind kind_;
    std::vector<std::string>* warnings_;
    std::unordered_set<InstanceId, InstanceIdHash> ids_;
    std::unordered_set<const Instance*> in_file_;
    std::unordered_set<std::string> used_;
};

// ---------------------------------------------------------------- reading

class NativeXmlReader {
public:
    LoadResult run(std::string_view text) { return run(parse_xml(text)); }

    LoadResult run(const XmlNode& doc) {
        NestedRead level;  // operations nest whole models; this bounds that
        if (doc.name != "goblocks")
            throw FormatError{"This is not a GoBlocks XML file (it does not start with <goblocks>)."};
        check_header(doc);

        for (const XmlNode& c : doc.children) {
            if (c.name != "Item") continue;  // later versions may add other blocks before or after
            result_.roots.push_back(create_tree(c));
        }
        NestedRead::count_instances(pending_.size());
        if (result_.kind == FileKind::Place &&
            (result_.roots.size() != 1 || !result_.roots[0]->is_a("DataModel")))
            throw FormatError{"This place file does not hold exactly one DataModel."};
        for (auto& [inst, item] : pending_) apply(*inst, *item);
        warn_duplicate_services(result_);
        return std::move(result_);
    }

private:
    void check_header(const XmlNode& doc) {
        const std::string* version = doc.attribute("version");
        auto v = version ? parse_int(*version) : std::nullopt;
        if (!v || *v < 1) throw FormatError{"This GoBlocks file has no valid format version."};
        if (*v > kNativeXmlVersion)
            throw FormatError{"This file was saved by a newer GoBlocks (format version " + std::to_string(*v) +
                              "). This version reads up to format version " + std::to_string(kNativeXmlVersion) + "."};
        const std::string* kind = doc.attribute("kind");
        if (kind && *kind == "place") result_.kind = FileKind::Place;
        else if (kind && *kind == "model") result_.kind = FileKind::Model;
        else throw FormatError{"This GoBlocks file does not say whether it is a place or a model."};

        if (const std::string* features = doc.attribute("features")) {
            size_t i = 0;
            while (i < features->size()) {
                size_t end = features->find(' ', i);
                if (end == std::string::npos) end = features->size();
                std::string f = features->substr(i, end - i);
                i = end + 1;
                if (f.empty()) continue;
                if (!is_known_feature(f))
                    throw FormatError{"This file uses \"" + f + "\", which this version of GoBlocks does not support. "
                                      "Open it with a newer GoBlocks."};
            }
        }
    }

    // Creates the instances for an <Item> and every <Item> inside it.
    std::shared_ptr<Instance> create_tree(const XmlNode& top) {
        std::shared_ptr<Instance> root;
        std::vector<std::tuple<const XmlNode*, Instance*, int>> stack{{&top, nullptr, 1}};
        while (!stack.empty()) {
            auto [item, parent, depth] = stack.back();
            stack.pop_back();
            if (depth > kMaxTreeDepth)
                throw FormatError{"Instances in this file are nested more than " + std::to_string(kMaxTreeDepth) +
                                  " levels deep."};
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
        const api::ClassInfo* info = Reflection::get().find_class(class_name);
        std::shared_ptr<Instance> inst;
        if (info && !(info->flags & api::Abstract) && class_name != "UnsupportedInstance") {
            inst = Instance::create(class_name, Access::Engine);
        } else {
            inst = Instance::create("UnsupportedInstance", Access::Engine);
            inst->preserved_data().original_class = class_name;
        }

        const std::string* id_text = item.attribute("id");
        std::optional<InstanceId> id = id_text ? InstanceId::parse(*id_text) : std::nullopt;
        if (id && !id->is_null() && by_id_.emplace(*id, inst.get()).second) {
            inst->set_id(*id);
        } else {
            result_.warnings.push_back("An instance of " + class_name + " on line " + std::to_string(item.line) +
                                       (id ? " has the same ID as another one" : " has no valid ID") +
                                       "; it was given a new one.");
            by_id_.emplace(inst->id(), inst.get());
        }
        pending_.emplace_back(inst.get(), &item);
        return inst;
    }

    std::optional<Instance*> resolve(std::string_view text) {
        if (text == "null" || text.empty()) return nullptr;
        auto id = InstanceId::parse(text);
        if (!id) return std::nullopt;
        auto it = by_id_.find(*id);
        if (it == by_id_.end()) return std::nullopt;
        return it->second;
    }

    static RawProperty keep(const XmlNode& e, const char* origin) {
        RawProperty raw;
        const std::string* name = e.attribute("name");
        raw.name = name ? *name : std::string();
        raw.type = e.name;
        raw.origin = origin;
        write_xml_element(raw.data, e, 0);
        return raw;
    }

    void apply(Instance& inst, const XmlNode& item) {
        bool stand_in = is_unsupported_stand_in(inst);
        if (const XmlNode* props = item.child("Properties")) {
            for (const XmlNode& e : props->children) {
                if (e.name == "Raw") read_raw(inst, e, stand_in);
                else if (!read_property(inst, e)) inst.preserved_data().properties.push_back(keep(e, kNativeOrigin));
            }
        }
        if (const XmlNode* attrs = item.child("Attributes")) {
            for (const XmlNode& e : attrs->children) {
                const std::string* name = e.attribute("name");
                auto v = decode_attribute(e);
                bool done = false;
                if (name && v) {
                    try {
                        inst.set_attribute(*name, *v);
                        done = true;
                    } catch (const PropertyError&) {
                    }
                }
                if (!done) inst.preserved_data().properties.push_back(keep(e, kNativeAttributeOrigin));
            }
        }
        if (const XmlNode* op = item.child("Operation")) read_operation(inst, *op);
    }

    // The sources nest as a model: read them with a reader of their own.
    void read_operation(Instance& inst, const XmlNode& block) {
        std::optional<Value> size, cframe;
        for (const XmlNode& e : block.children) {
            const std::string* name = e.attribute("name");
            if (!name) continue;
            if (*name == "OriginalSize") size = decode_attribute(e);
            else if (*name == "OriginalCFrame") cframe = decode_attribute(e);
        }
        if (!size || !cframe || !std::holds_alternative<Vector3>(*size) || !std::holds_alternative<CFrame>(*cframe)) {
            result_.warnings.push_back(inst.name() + " has damaged solid modelling data; it was dropped.");
            return;
        }
        XmlNode model;
        model.name = "goblocks";
        model.set_attribute("version", std::to_string(kNativeXmlVersion));
        model.set_attribute("kind", "model");
        for (const XmlNode& c : block.children)
            if (c.name == "Item") model.children.push_back(c);
        LoadResult nested = NativeXmlReader().run(model);
        for (auto& w : nested.warnings) result_.warnings.push_back(std::move(w));
        restore_operation(inst, std::move(nested.roots), std::get<Vector3>(*size), std::get<CFrame>(*cframe),
                          result_.warnings);
    }

    bool read_property(Instance& inst, const XmlNode& e) {
        const std::string* name = e.attribute("name");
        if (!name) return false;
        const api::PropInfo* p = Reflection::get().find_property(inst.class_info(), *name);
        if (!p || (p->flags & api::NoSave)) return false;
        std::optional<Value> v;
        if (p->type == api::ValueType::Ref) {
            if (e.name != "Ref") return false;
            auto target = resolve(e.text);
            if (!target) {
                result_.warnings.push_back(inst.name() + "." + *name + " points to an instance that is not in the file; it was left empty.");
                target = nullptr;
            }
            v = InstanceRef{*target};
        } else {
            v = decode_property(e, *p);
        }
        if (!v) return false;
        try {
            inst.set(*name, std::move(*v), Access::Engine);
            return true;
        } catch (const PropertyError&) {
            return false;
        }
    }

    void read_raw(Instance& inst, const XmlNode& wrap, bool stand_in) {
        const std::string* origin = wrap.attribute("origin");
        bool one_element = wrap.children.size() == 1 && wrap.text.empty() && !wrap.attribute("encoding");
        if (origin && *origin == kRobloxXmlOrigin && one_element) {
            const XmlNode& e = wrap.children[0];
            // Values imported from Roblox are retried each time a file
            // opens, so they come to life once GoBlocks supports them.
            RefResolver refs = [this](std::string_view referent) -> std::optional<Instance*> {
                if (referent == "null") return nullptr;
                auto id = id_from_referent(referent);
                if (!id) return std::nullopt;
                auto it = by_id_.find(*id);
                if (it == by_id_.end()) return std::nullopt;
                return it->second;
            };
            if (!stand_in && apply_roblox_property(inst, e, refs)) return;
            inst.preserved_data().properties.push_back(keep(e, kRobloxXmlOrigin));
            return;
        }
        RawProperty raw;
        raw.origin = origin ? *origin : std::string("unknown");
        if (const std::string* n = wrap.attribute("name")) raw.name = *n;
        if (const std::string* t = wrap.attribute("type")) raw.type = *t;
        // The XML origins promise that `data` is exactly one element, and
        // only the path above produces that. Anything else claiming one (a
        // hand edit, a damaged file, a writer fallback) is kept as plain
        // bytes, so a later save can always write it.
        bool xml_origin = raw.origin == kRobloxXmlOrigin || raw.origin == kNativeOrigin ||
                          raw.origin == kNativeAttributeOrigin;
        if (xml_origin) {
            result_.warnings.push_back("A kept value on line " + std::to_string(wrap.line) +
                                       " was not in the expected form; it was kept as raw bytes.");
            raw.origin = "unknown";
        }
        if (!wrap.children.empty()) {  // keep the whole element so nothing is lost
            raw.type = "Raw";
            raw.data.clear();
            write_xml_element(raw.data, wrap, 0);
            inst.preserved_data().properties.push_back(std::move(raw));
            return;
        }
        const std::string* enc = wrap.attribute("encoding");
        std::optional<std::string> data = (enc && *enc == "base64") ? base64_decode(wrap.text) : std::optional(wrap.text);
        if (!data) {
            result_.warnings.push_back("A kept value on line " + std::to_string(wrap.line) + " could not be read and was dropped.");
            return;
        }
        raw.data = std::move(*data);
        inst.preserved_data().properties.push_back(std::move(raw));
    }

    LoadResult result_;
    std::unordered_map<InstanceId, Instance*, InstanceIdHash> by_id_;
    std::vector<std::pair<Instance*, const XmlNode*>> pending_;
};

}  // namespace

std::string write_native_xml(std::span<Instance* const> roots, FileKind kind, std::vector<std::string>* warnings) {
    return NativeXmlWriter(kind, warnings).run(roots);
}

LoadResult read_native_xml(std::string_view text) { return NativeXmlReader().run(text); }

}  // namespace goblocks::formats
