// Physical properties of parts: the default density, friction and
// elasticity of each Material, a part's effective properties, and how two
// touching surfaces combine theirs.
#pragma once

#include <cstdint>

#include "engine/core/value.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::physics {

// Defaults for an Enum.Material value. Unknown values get Plastic's.
PhysicalProperties material_properties(int32_t material);

// What BasePart.CurrentPhysicalProperties reports: CustomPhysicalProperties
// when set, otherwise the Material's defaults. Values are clamped to the
// ranges scripts are allowed to set.
PhysicalProperties effective_properties(const Instance& part);

// Friction or elasticity of a contact between two surfaces: a weighted
// average that leans towards the surface with the larger weight.
float combine(float a, float weight_a, float b, float weight_b);

}  // namespace goblocks::physics
