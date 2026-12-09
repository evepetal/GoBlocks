// Animator, AnimationTrack and the old Humanoid:LoadAnimation. Behaviour
// follows the Creator Hub pages for Animator and AnimationTrack; where they
// are silent, engine/animation says what we chose.
#include "animation_api.hpp"

#include <lua.h>
#include <lualib.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bindings.hpp"
#include "engine/animation/animator.hpp"
#include "luau_util.hpp"
#include "script_vm.hpp"
#include "signals.hpp"

namespace goblocks::script {

struct AnimationState {
    // One per Animator instance a script has loaded an animation on.
    std::vector<std::shared_ptr<animation::Animator>> animators;
    // Clips by AnimationId; nullptr records a failed load (warned once).
    std::map<std::string, std::shared_ptr<const animation::Clip>, std::less<>> clips;
};

namespace {

AnimationState& state(ScriptVM& vm) {
    if (!vm.animation_state()) vm.animation_state() = std::make_shared<AnimationState>();
    return *vm.animation_state();
}

std::shared_ptr<animation::Animator> animator_for(ScriptVM& vm, Instance& inst) {
    AnimationState& s = state(vm);
    for (const auto& a : s.animators)
        if (a->instance().get() == &inst) return a;
    s.animators.push_back(std::make_shared<animation::Animator>(inst.shared_from_this()));
    return s.animators.back();
}

struct Found {
    animation::Animator* animator = nullptr;
    std::shared_ptr<animation::Track> track;
};

Found find_track(ScriptVM& vm, const Instance& inst) {
    for (const auto& a : state(vm).animators)
        if (auto t = a->find(inst)) return {a.get(), t};
    return {};
}

Found check_track(lua_State* L) {
    Instance& inst = check_instance(L, 1);
    Found f = find_track(ScriptVM::from(L), inst);
    if (!f.track) luaL_error(L, "this AnimationTrack was not loaded by an Animator in this world");
    return f;
}

bool in_game(const Instance& inst) {
    for (const Instance* p = inst.parent(); p; p = p->parent())
        if (p->is_a("DataModel")) return true;
    return false;
}

std::shared_ptr<const animation::Clip> clip_for(ScriptVM& vm, const std::string& id) {
    AnimationState& s = state(vm);
    if (auto it = s.clips.find(id); it != s.clips.end()) return it->second;
    std::string error;
    auto clip = animation::load_clip(id, error);
    if (!clip) vm.output(OutputKind::Warning, "Animation \"" + id + "\" did not load: " + error);
    s.clips.emplace(id, clip);
    return clip;
}

int load_on(lua_State* L, Instance& animator_inst) {
    Instance* animation = to_instance(L, 2);
    if (!animation || !animation->is_a("Animation")) luaL_typeerrorL(L, 2, "Animation");
    if (!in_game(animator_inst)) luaL_error(L, "LoadAnimation needs the Animator to be inside the game");
    ScriptVM& vm = ScriptVM::from(L);
    const Value id_value = animation->get("AnimationId", Access::Engine);
    const std::string* id_text = std::get_if<std::string>(&id_value);
    const std::string id = id_text ? *id_text : std::string();
    auto clip = clip_for(vm, id);
    std::shared_ptr<animation::Track> track =
        guarded(L, [&] { return animator_for(vm, animator_inst)->load(*animation, clip); });
    push_instance(L, track->instance.get());
    return 1;
}

int m_load_animation(lua_State* L) { return load_on(L, check_instance(L, 1)); }

// Humanoid:LoadAnimation and AnimationController:LoadAnimation (both
// deprecated) load through the Animator child, adding one if there is none.
int m_load_animation_old(lua_State* L) {
    Instance& owner = check_instance(L, 1);
    Instance* animator = nullptr;
    for (const auto& c : owner.children())
        if (c->is_a("Animator")) {
            animator = c.get();
            break;
        }
    if (!animator) {
        auto made = Instance::create("Animator", Access::Engine);
        made->set_parent(&owner);
        animator = made.get();
    }
    return load_on(L, *animator);
}

int m_get_playing_tracks(lua_State* L) {
    Instance& inst = check_instance(L, 1);
    ScriptVM& vm = ScriptVM::from(L);
    lua_newtable(L);
    int n = 0;
    for (const auto& a : state(vm).animators)
        if (a->instance().get() == &inst)
            for (const auto& t : a->playing_tracks()) {
                push_instance(L, t->instance.get());
                lua_rawseti(L, -2, ++n);
            }
    return 1;
}

double opt(lua_State* L, int idx, double fallback) { return luaL_optnumber(L, idx, fallback); }

int m_play(lua_State* L) {
    Found f = check_track(L);
    f.animator->play(*f.track, opt(L, 2, 0.1), opt(L, 3, 1), opt(L, 4, 1));
    return 0;
}
int m_stop(lua_State* L) {
    Found f = check_track(L);
    f.animator->stop(*f.track, opt(L, 2, 0.1));
    return 0;
}
int m_adjust_speed(lua_State* L) {
    Found f = check_track(L);
    f.animator->adjust_speed(*f.track, opt(L, 2, 1));
    return 0;
}
int m_adjust_weight(lua_State* L) {
    Found f = check_track(L);
    f.animator->adjust_weight(*f.track, opt(L, 2, 1), opt(L, 3, 0.1));
    return 0;
}

int m_get_time_of_keyframe(lua_State* L) {
    Found f = check_track(L);
    std::string name = luaL_checkstring(L, 2);
    for (const auto& k : f.track->clip->keyframes)
        if (k.name == name) {
            lua_pushnumber(L, k.time);
            return 1;
        }
    luaL_error(L, "no keyframe named \"%s\" in this animation", name.c_str());
}

int m_get_marker_reached_signal(lua_State* L) {
    Found f = check_track(L);
    std::string name = luaL_checkstring(L, 2);
    std::shared_ptr<animation::Track> track = f.track;
    ConnectFn connect = [track, name](EventHandler handler) {
        return track->marker_reached.connect([handler, name](const std::string& marker, const std::string& value) {
            if (marker != name) return;
            handler([value](lua_State* L) {
                push_arg(L, value);
                return 1;
            });
        });
    };
    push_signal(L, "MarkerReached", std::move(connect), track);
    return 1;
}

const luaL_Reg kAnimatorMethods[] = {{"LoadAnimation", m_load_animation},
                                     {"GetPlayingAnimationTracks", m_get_playing_tracks},
                                     {nullptr, nullptr}};
const luaL_Reg kOldLoadMethods[] = {{"LoadAnimation", m_load_animation_old}, {nullptr, nullptr}};
const luaL_Reg kTrackMethods[] = {{"Play", m_play},
                                  {"Stop", m_stop},
                                  {"AdjustSpeed", m_adjust_speed},
                                  {"AdjustWeight", m_adjust_weight},
                                  {"GetTimeOfKeyframe", m_get_time_of_keyframe},
                                  {"GetMarkerReachedSignal", m_get_marker_reached_signal},
                                  {nullptr, nullptr}};

template <class... Args>
void add_track_event(lua_State* L, const char* name, Signal<Args...> animation::Track::*member) {
    add_class_event(L, "AnimationTrack", name, [name, member](lua_State* L, const std::shared_ptr<Instance>& inst) {
        Found f = find_track(ScriptVM::from(L), *inst);
        if (!f.track) luaL_error(L, "this AnimationTrack was not loaded by an Animator in this world");
        push_signal(L, name, (*f.track).*member, f.track);
    });
}

}  // namespace

void step_animators(ScriptVM& vm, double dt) {
    if (!vm.animation_state()) return;  // no script has animated anything
    AnimationState& s = *vm.animation_state();
    std::erase_if(s.animators, [](const auto& a) { return !a->instance(); });
    // A copy: track events run scripts, which may add Animators.
    const auto animators = s.animators;
    for (const auto& a : animators) {
        a->step(dt);
        // shortcut: the client world has no physics yet (editor/play.cpp),
        // so nothing else turns Transform into part positions there. Drop
        // this once the client simulates its own character.
        std::shared_ptr<Instance> self = a->instance();
        if (vm.side() == Side::Client && self && self->parent() && self->parent()->parent())
            animation::pose_parts(*self->parent()->parent());
    }
}

void register_animation_api(lua_State* L) {
    add_class_methods(L, "Animator", kAnimatorMethods);
    add_class_methods(L, "Humanoid", kOldLoadMethods);
    add_class_methods(L, "AnimationController", kOldLoadMethods);
    add_class_methods(L, "AnimationTrack", kTrackMethods);
    add_class_event(L, "Animator", "AnimationPlayed", [](lua_State* L, const std::shared_ptr<Instance>& inst) {
        ScriptVM& vm = ScriptVM::from(L);
        std::shared_ptr<animation::Animator> a = animator_for(vm, *inst);
        push_signal(L, "AnimationPlayed", a->animation_played, a);
    });
    add_track_event(L, "Stopped", &animation::Track::stopped);
    add_track_event(L, "Ended", &animation::Track::ended);
    add_track_event(L, "DidLoop", &animation::Track::did_loop);
    add_track_event(L, "KeyframeReached", &animation::Track::keyframe_reached);
}

}  // namespace goblocks::script
