#include "material_variants.hpp"

#include "reflection.hpp"

namespace goblocks {

namespace {

const Instance* find_in(const Instance& parent, int32_t material, const std::string& name) {
    for (const auto& c : parent.children()) {
        if (c->is_a("MaterialVariant") && c->name() == name &&
            std::get<EnumValue>(c->get("BaseMaterial")).value == material)
            return c.get();
        if (const Instance* found = find_in(*c, material, name)) return found;
    }
    return nullptr;
}

}  // namespace

std::string material_override_property(int32_t material) {
    const api::EnumInfo* e = Reflection::get().find_enum("Material");
    if (!e) return "";
    for (uint16_t i = 0; i < e->count; ++i)
        if (e->items[i].value == material) {
            std::string prop = std::string(e->items[i].name) + "Name";
            // Only the materials MaterialService lists have an override.
            const api::ClassInfo* s = Reflection::get().find_class("MaterialService");
            return s && Reflection::get().find_property(*s, prop) ? prop : "";
        }
    return "";
}

const Instance* find_material_variant(const Instance& material_service, int32_t material, const std::string& name) {
    return name.empty() ? nullptr : find_in(material_service, material, name);
}

const Instance* part_material_variant(const Instance& material_service, const Instance& part) {
    const int32_t material = std::get<EnumValue>(part.get("Material")).value;
    std::string name = std::get<std::string>(part.get("MaterialVariant"));
    if (name.empty()) {
        const std::string prop = material_override_property(material);
        if (!prop.empty()) name = std::get<std::string>(material_service.get(prop));
    }
    return find_material_variant(material_service, material, name);
}

}  // namespace goblocks
