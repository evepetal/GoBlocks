// What a transform tool acts on, and the box its handles sit around.
//
// The selection can hold parts, Models, Folders or anything else. The tools
// move BaseParts only, so a selected Model or Folder stands for every part
// inside it, as in Studio. Non-spatial selections (a Script, a service)
// give no targets and the tools show no handles.
#pragma once

#include <vector>

#include "engine/core/instance.hpp"
#include "transform.hpp"

namespace goblocks::tools {

// Every BasePart in the selection or under it, each listed once, in
// selection order. Parts under a selected part (a part can hold parts) are
// included too.
std::vector<Instance*> collect_targets(const std::vector<Instance*>& selection);

// Which axes the handles follow.
enum class Space {
    World,  // the world's X, Y and Z
    Local,  // the axes of the primary part
};

// A box around the targets: `frame` is its centre and orientation, `size`
// its full extents along the frame's own axes.
struct TransformBox {
    CFrame frame;
    Vec3 size;
};

// The primary part sets the orientation in Local space and for scaling: the
// last selected item's part (the PrimaryPart of a Model, or its first part).
Instance* primary_part(const std::vector<Instance*>& selection, const std::vector<Instance*>& targets);

// The smallest box around every target part's corners, aligned with
// `orientation`'s axes (its position is ignored).
TransformBox fit_box(const std::vector<Instance*>& targets, const CFrame& orientation);

// Reading a part's transform. A part with no stored value reports the class
// default (Size 4, 1, 2), like everywhere else in the engine.
CFrame part_cframe(const Instance& part);
Vec3 part_size(const Instance& part);

}  // namespace goblocks::tools
