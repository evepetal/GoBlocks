// Which MaterialVariant a part uses (design note 0035). Shared by the
// renderer, which draws it, and scripts (MaterialService methods), so the
// two always agree.
#pragma once

#include <cstdint>
#include <string>

#include "instance.hpp"

namespace goblocks {

// The MaterialService property that names the place-wide override for a
// base material ("PlasticName" for Plastic), or "" for a material that
// cannot be overridden (Air, Water, Neon, Glass, ForceField) or is unknown.
std::string material_override_property(int32_t material);

// The first MaterialVariant under MaterialService, in tree order, with this
// name and this BaseMaterial; null when there is none or name is empty.
const Instance* find_material_variant(const Instance& material_service, int32_t material, const std::string& name);

// The variant a part is drawn with: the one its MaterialVariant names, or
// with that empty, the override MaterialService names for its Material.
// Null for neither, or a name no variant has.
const Instance* part_material_variant(const Instance& material_service, const Instance& part);

}  // namespace goblocks
