// Animator and AnimationTrack for scripts (private to engine/script). The
// playing itself is engine/animation; this file only binds it to Luau and
// steps it each played frame.
#pragma once

namespace goblocks::script {

class ScriptVM;

// Advances every Animator a script has used in this VM by dt seconds and
// writes the rigs' Motor6D.Transform. On the client side, which has no
// physics yet, it also moves the parts to match (animation::pose_parts).
// run_service.cpp calls it after PreAnimation, before PreSimulation.
void step_animators(ScriptVM& vm, double dt);

}  // namespace goblocks::script
