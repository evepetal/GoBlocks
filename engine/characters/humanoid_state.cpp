// Humanoid state rules, health and death. See humanoid_state.hpp and
// docs/design/0033-humanoid-states.md.
#include "humanoid_state.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace goblocks::characters {

namespace {

bool get_bool(const Instance& i, const char* prop) { return std::get<bool>(i.get(prop, Access::Engine)); }
double get_number(const Instance& i, const char* prop) { return std::get<double>(i.get(prop, Access::Engine)); }

int64_t disabled_mask(const Instance& humanoid) {
    return std::get<int64_t>(humanoid.get("DisabledStates", Access::Engine));
}

// RunSpeed changes smaller than this are not written, so a character
// walking at a steady speed does not fire Running every step. Our number.
constexpr double kRunSpeedStep = 0.1;

}  // namespace

HumanoidState get_state(const Instance& humanoid) {
    return static_cast<HumanoidState>(std::get<EnumValue>(humanoid.get("State", Access::Engine)).value);
}

void set_state(Instance& humanoid, HumanoidState state) {
    humanoid.set("State", EnumValue{"HumanoidStateType", int32_t(state)}, Access::Engine);
}

bool state_enabled(const Instance& humanoid, HumanoidState state) {
    return !(disabled_mask(humanoid) & (int64_t(1) << int(state)));
}

void set_state_enabled(Instance& humanoid, HumanoidState state, bool enabled) {
    int64_t bit = int64_t(1) << int(state);
    int64_t mask = disabled_mask(humanoid);
    humanoid.set("DisabledStates", enabled ? (mask & ~bit) : (mask | bit), Access::Engine);
}

HumanoidState next_state(const Instance& humanoid, const StateInputs& in) {
    using S = HumanoidState;
    const S cur = get_state(humanoid);
    if (cur == S::Dead) return S::Dead;
    if (state_enabled(humanoid, S::Dead)) {
        if (get_number(humanoid, "Health") <= 0) return S::Dead;
        if (get_bool(humanoid, "RequiresNeck") && !neck_intact(humanoid)) return S::Dead;
    }
    if (!get_bool(humanoid, "EvaluateStateMachine")) return cur;

    // Enter s if it is enabled, else stay where we are.
    auto pick = [&](S s) { return state_enabled(humanoid, s) ? s : cur; };

    // shortcut: these change only when a script calls ChangeState; the
    // reference engine also leaves FallingDown and Ragdoll on its own after
    // a while. Add timers here when the Animate script needs them.
    if (cur == S::Physics || cur == S::Ragdoll || cur == S::FallingDown) return cur;
    if (get_bool(humanoid, "PlatformStand")) return pick(S::PlatformStanding);
    if (get_bool(humanoid, "Sit")) return pick(S::Seated);
    if (!in.on_floor) return pick(S::Freefall);

    const bool jump = get_bool(humanoid, "Jump");
    if (cur == S::Jumping) {
        // Still on the floor: the jump has just started (rising) or was
        // blocked straight away (not rising), which counts as landing.
        return in.vertical_speed > 0 ? S::Jumping : pick(S::Landed);
    }
    if (jump) return pick(S::Jumping);
    if (cur == S::Freefall) return pick(S::Landed);
    return pick(S::Running);
}

void update_state(Instance& humanoid, const StateInputs& in) {
    using S = HumanoidState;
    const double max_health = get_number(humanoid, "MaxHealth");
    const double health = get_number(humanoid, "Health");
    const double clamped = std::clamp(health, 0.0, std::max(max_health, 0.0));
    if (clamped != health) humanoid.set("Health", clamped, Access::Engine);

    // Jumping out of a seat stands up first.
    if (get_bool(humanoid, "Sit") && get_bool(humanoid, "Jump") && get_state(humanoid) == S::Seated)
        humanoid.set("Sit", false, Access::Engine);

    const S before = get_state(humanoid);
    const S after = next_state(humanoid, in);
    if (after != before) set_state(humanoid, after);
    // Health above 0 while Dead means the death is not handled yet: a
    // script can ChangeState to Dead, which only sets the state.
    if (after == S::Dead && (before != S::Dead || get_number(humanoid, "Health") > 0)) {
        if (get_number(humanoid, "Health") != 0) humanoid.set("Health", 0.0, Access::Engine);
        if (get_bool(humanoid, "BreakJointsOnDeath")) break_joints(humanoid);
    }

    // RunSpeed is -1 when not Running, so entering Running at a standstill
    // still changes it (scripts see Running(0)).
    const double speed = after == S::Running ? std::max(in.horizontal_speed, 0.0) : -1.0;
    const double old_speed = get_number(humanoid, "RunSpeed");
    if ((speed < 0) != (old_speed < 0) || std::abs(speed - old_speed) > kRunSpeedStep)
        humanoid.set("RunSpeed", speed, Access::Engine);
}

bool neck_intact(const Instance& humanoid) {
    const Instance* model = humanoid.parent();
    if (!model) return true;
    const Instance* head = model->find_first_child("Head");
    if (!head || !head->is_a("BasePart")) return true;  // nothing to hold on
    // Look for a joint named Neck anywhere in the model that holds the head.
    std::vector<const Instance*> stack{model};
    while (!stack.empty()) {
        const Instance* i = stack.back();
        stack.pop_back();
        if (i->is_a("JointInstance") && i->name() == "Neck") {
            const Instance* p0 = std::get<InstanceRef>(i->get("Part0", Access::Engine)).get();
            const Instance* p1 = std::get<InstanceRef>(i->get("Part1", Access::Engine)).get();
            if (p0 == head || p1 == head) return true;
        }
        for (const auto& c : i->children()) stack.push_back(c.get());
    }
    return false;
}

void break_joints(Instance& humanoid) {
    Instance* model = humanoid.parent();
    if (!model) return;
    std::vector<std::shared_ptr<Instance>> joints;
    std::vector<Instance*> stack{model};
    while (!stack.empty()) {
        Instance* i = stack.back();
        stack.pop_back();
        for (const auto& c : i->children()) {
            if (c->is_a("JointInstance") || c->is_a("WeldConstraint")) joints.push_back(c);
            else stack.push_back(c.get());
        }
    }
    for (const auto& j : joints) j->set_parent(nullptr);
}

}  // namespace goblocks::characters
