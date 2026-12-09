// Converting engine property values to Luau values and back.
#include <lua.h>
#include <lualib.h>

#include <string>

#include "bindings.hpp"
#include "luau_util.hpp"
#include "types/types.hpp"

namespace goblocks::script {

void push_value(lua_State* L, const Value& v) {
    std::visit(
        [L](const auto& x) {
            using X = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<X, Nil>) lua_pushnil(L);
            else if constexpr (std::is_same_v<X, bool>) lua_pushboolean(L, x);
            else if constexpr (std::is_same_v<X, int64_t>) lua_pushnumber(L, double(x));
            else if constexpr (std::is_same_v<X, double>) lua_pushnumber(L, x);
            else if constexpr (std::is_same_v<X, std::string>) lua_pushlstring(L, x.data(), x.size());
            else if constexpr (std::is_same_v<X, Color3>) push_color3(L, x);
            else if constexpr (std::is_same_v<X, Vector2>) push_vector2(L, x);
            else if constexpr (std::is_same_v<X, Vector3>) push_vector3(L, x);
            else if constexpr (std::is_same_v<X, UDim>) push_udim(L, x);
            else if constexpr (std::is_same_v<X, UDim2>) push_udim2(L, x);
            else if constexpr (std::is_same_v<X, Rect>) push_rect(L, x);
            else if constexpr (std::is_same_v<X, BrickColor>) push_brickcolor(L, x);
            else if constexpr (std::is_same_v<X, Faces>) push_faces(L, x);
            else if constexpr (std::is_same_v<X, CFrame>) push_cframe(L, x);
            else if constexpr (std::is_same_v<X, std::optional<PhysicalProperties>>) {
                if (x) push_physical_properties(L, *x);
                else lua_pushnil(L);
            }
            else if constexpr (std::is_same_v<X, EnumValue>) push_enum_item(L, x.enum_name, x.value);
            else if constexpr (std::is_same_v<X, InstanceRef>) push_instance(L, x.get());
            else if constexpr (std::is_same_v<X, NumberRange>) push_udata(L, kTagNumberRange, x);
            else if constexpr (std::is_same_v<X, NumberSequence>) push_udata(L, kTagNumberSequence, x);
            else if constexpr (std::is_same_v<X, ColorSequence>) push_udata(L, kTagColorSequence, x);
            else static_assert(sizeof(X) == 0, "push_value: add the new Value type here");
        },
        v);
}

namespace {

[[noreturn]] void mismatch(lua_State* L, int idx, const api::PropInfo& p, const char* expected) {
    luaL_error(L, "Unable to assign property %s. %s expected, got %s", p.name, expected, luaL_typename(L, idx));
}

}  // namespace

Value to_property_value(lua_State* L, int idx, const api::PropInfo& p) {
    using T = api::ValueType;
    int t = lua_type(L, idx);
    switch (p.type) {
        case T::Bool:
            if (t != LUA_TBOOLEAN) mismatch(L, idx, p, "bool");
            return bool(lua_toboolean(L, idx));
        case T::Int:
            if (t != LUA_TNUMBER) mismatch(L, idx, p, "int");
            return int64_t(lua_tonumber(L, idx));
        case T::Float:
        case T::Double:
            if (t != LUA_TNUMBER) mismatch(L, idx, p, "number");
            return double(lua_tonumber(L, idx));
        case T::String:
        case T::Source:
        case T::Content: {
            // Numbers become text, as they do in the reference engine.
            if (t != LUA_TSTRING && t != LUA_TNUMBER) mismatch(L, idx, p, "string");
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            return std::string(s, n);
        }
        case T::Color3:
            if (lua_userdatatag(L, idx) != kTagColor3) mismatch(L, idx, p, "Color3");
            return check_color3(L, idx);
        case T::Vector2:
            if (lua_userdatatag(L, idx) != kTagVector2) mismatch(L, idx, p, "Vector2");
            return check_vector2(L, idx);
        case T::Vector3:
            if (t != LUA_TVECTOR) mismatch(L, idx, p, "Vector3");
            return check_vector3(L, idx);
        case T::CFrame:
            if (lua_userdatatag(L, idx) != kTagCFrame) mismatch(L, idx, p, "CFrame");
            return check_cframe(L, idx);
        case T::UDim:
            if (lua_userdatatag(L, idx) != kTagUDim) mismatch(L, idx, p, "UDim");
            return check_udim(L, idx);
        case T::UDim2:
            if (lua_userdatatag(L, idx) != kTagUDim2) mismatch(L, idx, p, "UDim2");
            return check_udim2(L, idx);
        case T::Rect:
            if (lua_userdatatag(L, idx) != kTagRect) mismatch(L, idx, p, "Rect");
            return check_rect(L, idx);
        case T::BrickColor:
            if (lua_userdatatag(L, idx) != kTagBrickColor) mismatch(L, idx, p, "BrickColor");
            return check_brickcolor(L, idx);
        case T::Faces:
            if (lua_userdatatag(L, idx) != kTagFaces) mismatch(L, idx, p, "Faces");
            return check_faces(L, idx);
        case T::NumberRange:
            if (lua_userdatatag(L, idx) != kTagNumberRange) mismatch(L, idx, p, "NumberRange");
            return check_udata<NumberRange>(L, idx, kTagNumberRange, "NumberRange");
        case T::NumberSequence:
            if (lua_userdatatag(L, idx) != kTagNumberSequence) mismatch(L, idx, p, "NumberSequence");
            return check_udata<NumberSequence>(L, idx, kTagNumberSequence, "NumberSequence");
        case T::ColorSequence:
            if (lua_userdatatag(L, idx) != kTagColorSequence) mismatch(L, idx, p, "ColorSequence");
            return check_udata<ColorSequence>(L, idx, kTagColorSequence, "ColorSequence");
        case T::PhysicalProperties:
            if (t == LUA_TNIL) return std::optional<PhysicalProperties>{};
            if (lua_userdatatag(L, idx) != kTagPhysicalProperties) mismatch(L, idx, p, "PhysicalProperties");
            return std::optional<PhysicalProperties>{check_physical_properties(L, idx)};
        case T::Ref:
            if (t == LUA_TNIL) return InstanceRef{};
            if (Instance* i = to_instance(L, idx)) return InstanceRef{i};
            mismatch(L, idx, p, p.type_arg);
        case T::Enum: {
            const api::EnumInfo* e = Reflection::get().find_enum(p.type_arg);
            EnumValue out;
            if (!e || !resolve_enum(L, idx, *e, out))
                luaL_error(L, "Invalid value for enum %s", p.type_arg);
            return out;
        }
    }
    mismatch(L, idx, p, "value");
}

Value to_value(lua_State* L, int idx) {
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: return bool(lua_toboolean(L, idx));
        case LUA_TNUMBER: return double(lua_tonumber(L, idx));
        case LUA_TSTRING: {
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            return std::string(s, n);
        }
        case LUA_TVECTOR: return check_vector3(L, idx);
        case LUA_TUSERDATA: break;
        default: return Nil{};
    }
    switch (lua_userdatatag(L, idx)) {
        case kTagColor3: return check_color3(L, idx);
        case kTagVector2: return check_vector2(L, idx);
        case kTagCFrame: return check_cframe(L, idx);
        case kTagUDim: return check_udim(L, idx);
        case kTagUDim2: return check_udim2(L, idx);
        case kTagRect: return check_rect(L, idx);
        case kTagBrickColor: return check_brickcolor(L, idx);
        case kTagFaces: return check_faces(L, idx);
        case kTagPhysicalProperties: return std::optional<PhysicalProperties>{check_physical_properties(L, idx)};
        case kTagEnumItem: return *to_enum_item(L, idx);
        case kTagInstance: return InstanceRef{to_instance(L, idx)};
        default: return Nil{};
    }
}

}  // namespace goblocks::script
