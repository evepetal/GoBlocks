// BasePart.Touched and BasePart.TouchEnded. Physics finds the touches and
// scripting does not know about physics, so whoever owns both (Play in the
// editor) hands this module the physics world's two signals:
//
//     script::set_touch_events(runner.vm(), physics.touched(), physics.touch_ended());
//
// Each signal fires as (part, other part); a script handler connected to
// part.Touched gets the other part. A VM that was never given signals (the
// client world, plugins, tests) still has both events: they never fire.
#pragma once

#include "engine/core/instance.hpp"
#include "engine/core/signal.hpp"

namespace goblocks::script {

class ScriptVM;

using TouchSignal = Signal<Instance*, Instance*>;

// Both signals must outlive vm: call this before the VM runs scripts.
void set_touch_events(ScriptVM& vm, TouchSignal& touched, TouchSignal& touch_ended);

}  // namespace goblocks::script
