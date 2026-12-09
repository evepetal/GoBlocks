// RunService's frame events, fired by the script runner at the points of
// a played frame (private to engine/script). The Luau side is
// run_service.cpp. Each event fires both its current and its older name:
//   PreRender and RenderStepped   (client only), before drawing
//   PreAnimation
//   PreSimulation and Stepped     before physics
//   PostSimulation and Heartbeat  after physics
#pragma once

namespace goblocks::script {

class ScriptVM;

// Runs functions bound with BindToRenderStep (lowest priority first),
// then fires PreRender and RenderStepped. Does nothing on the server.
void fire_pre_render(ScriptVM& vm, double dt);
// PreAnimation, then PreSimulation(dt) and Stepped(time, dt).
void fire_pre_simulation(ScriptVM& vm, double time, double dt);
// PostSimulation(dt) and Heartbeat(dt).
void fire_post_simulation(ScriptVM& vm, double dt);

}  // namespace goblocks::script
