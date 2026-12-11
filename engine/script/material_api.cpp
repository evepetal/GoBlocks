// MaterialService's methods: finding variants and the place-wide override
// per base material (design note 0035). The lookup itself is in
// engine/core/material_variants.hpp, shared with the renderer.
#include <lua.h>
#include <lualib.h>

#include "bindings.hpp"
#include "engine/core/material_variants.hpp"
#include "luau_util.hpp"

namespace goblocks::script {

namespace {

int32_t check_material(lua_State* L, int idx) {
    const api::EnumInfo* e = Reflection::get().find_enum("Material");
    EnumValue out;
    if (!e || !resolve_enum(L, idx, *e, out)) luaL_argerror(L, idx, "expected a Material");
    return out.value;
}

// The override property for a material, or an error for one that has none.
std::string check_override(lua_State* L, int idx) {
    std::string prop = material_override_property(check_material(L, idx));
    if (prop.empty()) luaL_argerror(L, idx, "this material cannot be overridden");
    return prop;
}

int m_get_material_variant(lua_State* L) {
    const Instance& service = check_instance(L, 1);
    const int32_t material = check_material(L, 2);
    const Instance* v = find_material_variant(service, material, luaL_checkstring(L, 3));
    push_instance(L, const_cast<Instance*>(v));  // nil when there is none
    return 1;
}

int m_get_base_material_override(lua_State* L) {
    const Instance& service = check_instance(L, 1);
    const std::string prop = check_override(L, 2);
    lua_pushstring(L, std::get<std::string>(service.get(prop)).c_str());
    return 1;
}

int m_set_base_material_override(lua_State* L) {
    Instance& service = check_instance(L, 1);
    const std::string prop = check_override(L, 2);
    const std::string name = luaL_checkstring(L, 3);
    guarded(L, [&] { service.set(prop, Value{name}, Access::Script); });
    return 0;
}

const luaL_Reg kMaterialServiceMethods[] = {{"GetMaterialVariant", m_get_material_variant},
                                            {"GetBaseMaterialOverride", m_get_base_material_override},
                                            {"SetBaseMaterialOverride", m_set_base_material_override},
                                            {nullptr, nullptr}};

}  // namespace

void register_material_api(lua_State* L) { add_class_methods(L, "MaterialService", kMaterialServiceMethods); }

}  // namespace goblocks::script
