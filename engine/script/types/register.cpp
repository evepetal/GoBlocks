// Installs every data type constructor (Vector3, CFrame, Color3...) into a
// new VM. Adding a type: write types/<name>.cpp with a register_<name>
// function, declare it in types.hpp, call it here, and add it to CMake.
#include "../bindings.hpp"
#include "types.hpp"

namespace goblocks::script {

void register_types(lua_State* L) {
    register_vector3(L);
    register_vector2(L);
    register_color3(L);
    register_cframe(L);
    register_udim(L);
    register_brickcolor(L);
    register_misc_types(L);
    register_sequences(L);
    register_random(L);
}

}  // namespace goblocks::script
