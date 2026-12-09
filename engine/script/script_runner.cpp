#include "script_runner.hpp"

#include <string>

#include "local_player.hpp"
#include "run_service.hpp"

namespace goblocks::script {
namespace {

bool enabled(const Instance& script) {
    return std::get<bool>(script.get("Enabled", Access::Engine)) &&
           !std::get<bool>(script.get("Disabled", Access::Engine));
}

// RunContext values, from api/enums.gbapi.
enum RunContext { Legacy = 0, Server = 1, Client = 2, Plugin = 3 };

RunContext run_context(const Instance& script) {
    return static_cast<RunContext>(std::get<EnumValue>(script.get("RunContext", Access::Engine)).value);
}

// The instance a Ref property points at, or null (an unset Ref reads as Nil).
const Instance* ref(const Instance& inst, std::string_view prop) {
    Value v = inst.get(prop, Access::Engine);
    const InstanceRef* r = std::get_if<InstanceRef>(&v);
    return r ? r->get() : nullptr;
}

bool has_ancestor(const Instance& inst, const Instance* ancestor) {
    for (const Instance* i = inst.parent(); i; i = i->parent())
        if (i == ancestor) return true;
    return false;
}

// The local player's containers LocalScripts run from.
bool in_local_player(const Instance& script, const Instance& game) {
    const Instance* players = nullptr;
    for (const auto& child : game.children())
        if (child->is_a("Players")) players = child.get();
    if (!players) return false;
    const Instance* player = ref(*players, "LocalPlayer");
    if (!player) return false;
    for (const auto& child : player->children())
        if ((child->is_a("PlayerScripts") || child->is_a("PlayerGui") || child->is_a("Backpack")) &&
            has_ancestor(script, child.get()))
            return true;
    const Instance* character = ref(*player, "Character");
    return character && has_ancestor(script, character);
}

}  // namespace

bool should_run(const Instance& script, const Instance& game, Side side) {
    if (!script.is_a("Script") || !enabled(script)) return false;
    // The service the script is under: the ancestor that is a child of game.
    const Instance* service = nullptr;
    for (const Instance* i = &script; i; i = i->parent())
        if (i->parent() == &game) service = i;
    if (!service || service == &script) return false;  // not in this place
    if (service->is_a("ServerStorage")) return false;

    if (script.is_a("LocalScript"))
        return side != Side::Server && (service->is_a("ReplicatedFirst") || in_local_player(script, game));
    switch (run_context(script)) {
        case Legacy:
            return side != Side::Client && (service->is_a("Workspace") || service->is_a("ServerScriptService"));
        case Server: return side != Side::Client;
        case Client: return side != Side::Server && !service->is_a("ServerScriptService");
        case Plugin: return false;
    }
    return false;
}

ScriptRunner::ScriptRunner(std::shared_ptr<Instance> game, OutputSink sink, VMLimits limits, Side side)
    : game_(std::move(game)), side_(side), vm_(game_, std::move(sink), limits) {
    vm_.set_playing(side);
    watch(*game_);
}

ScriptRunner::~ScriptRunner() {
    for (auto& [inst, connections] : watched_)
        for (Connection& c : connections) c.disconnect();
}

void ScriptRunner::start() {
    if (started_) return;
    started_ = true;
    update(*game_);
    // Its LocalScripts queue through ChildAdded. A client gets its player
    // from the server world instead.
    if (side_ != Side::Client) add_local_player(*game_, side_ == Side::Both);
    start_queued();
}

void ScriptRunner::pre_render(double dt) { fire_pre_render(vm_, dt); }

void ScriptRunner::pre_simulation(double dt) { fire_pre_simulation(vm_, now_, dt); }

void ScriptRunner::step(double dt) {
    start_queued();
    now_ += dt;
    fire_post_simulation(vm_, dt);
    vm_.step(now_);
}

void ScriptRunner::start_queued() {
    // Only scripts queued before this call start now. Scripts that the
    // ones started here bring in wait for the next step, so a script that
    // copies itself grows by one generation per step instead of looping
    // inside one frame. Past the cap the rest also wait a step.
    size_t waiting = queue_.size();
    for (int started = 0; started < kMaxStartsPerStep && waiting > 0; --waiting) {
        std::shared_ptr<Instance> script = queue_.front().lock();
        queue_.pop_front();
        // Things may have changed since it was queued: check again.
        if (!script || !in_game(script.get()) || vm_.has_run(script.get()) ||
            !should_run(*script, *game_, side_))
            continue;
        vm_.run_script(script);
        ++started;
    }
}

bool ScriptRunner::in_game(const Instance* inst) const {
    return inst == game_.get() || has_ancestor(*inst, game_.get());
}

void ScriptRunner::watch(Instance& inst) {
    if (watched_.count(&inst)) return;
    std::vector<Connection>& connections = watched_[&inst];
    connections.push_back(inst.child_added().connect([this](Instance* child) {
        if (!in_game(child)) return;  // a ChildRemoved handler already moved it on
        watch(*child);
        update(*child);
    }));
    connections.push_back(inst.child_removed().connect([this](Instance* child) {
        // A move inside the place fires ChildRemoved here and ChildAdded on
        // the new parent; only leaving the place stops scripts.
        if (in_game(child)) return;
        unwatch(*child);
    }));
    if (inst.is_a("Script")) {
        Instance* script = &inst;
        connections.push_back(inst.changed().connect([this, script](const std::string& prop) {
            if (prop == "RunContext") {
                vm_.stop_script(script);  // restarts below if it may run in the new context
                update_script(*script);
            } else if (prop == "Enabled" || prop == "Disabled") {
                update_script(*script);
            }
        }));
    }
    // A copy: a script started by a parent's watch can change this list.
    std::vector<std::shared_ptr<Instance>> children = inst.children();
    for (const auto& child : children) watch(*child);
}

void ScriptRunner::unwatch(Instance& inst) {
    std::vector<std::shared_ptr<Instance>> children = inst.children();
    for (const auto& child : children) unwatch(*child);
    vm_.stop_script(&inst);
    auto it = watched_.find(&inst);
    if (it == watched_.end()) return;
    for (Connection& c : it->second) c.disconnect();
    watched_.erase(it);
}

void ScriptRunner::update(Instance& inst) {
    if (inst.is_a("Script")) update_script(inst);
    for (const auto& child : inst.children()) update(*child);  // runs no Luau: starts are queued
}

void ScriptRunner::update_script(Instance& script) {
    if (!started_ || !in_game(&script)) return;
    bool running = vm_.has_run(&script);
    if (running && !enabled(script)) {
        vm_.stop_script(&script);
    } else if (!running && should_run(script, *game_, side_)) {
        queue_.push_back(script.weak_from_this());  // see queue_
    }
}

}  // namespace goblocks::script
