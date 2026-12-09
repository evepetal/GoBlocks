#include "animator.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <unordered_set>

#include "engine/core/error.hpp"
#include "engine/geometry/cframe_math.hpp"

namespace goblocks::animation {

namespace {

constexpr int32_t kCorePriority = 1000;  // Enum.AnimationPriority.Core

// Priority order: Core is the lowest, below Idle, though its value is 1000.
int rank(int32_t priority) { return priority == kCorePriority ? -1 : priority; }

template <class T>
T read(const Instance& i, const char* prop, T fallback) {
    Value v = i.get(prop, Access::Engine);
    if (auto* x = std::get_if<T>(&v)) return *x;
    return fallback;
}

void write(Instance& i, const char* prop, Value v) { i.set(prop, std::move(v), Access::Engine); }

double fade_rate(double from, double to, double fade) {
    return fade > 0 ? std::abs(to - from) / fade : std::numeric_limits<double>::infinity();
}

bool is_identity(const CFrame& c) {
    static const CFrame identity;
    return c.pos.x == 0 && c.pos.y == 0 && c.pos.z == 0 && c.rot == identity.rot;
}

// The rig's Motor6Ds by the name of the part each one moves.
// shortcut: walks the rig every step (a character is ~50 instances);
// cache it with ChildAdded/Removed watching if big rigs make this show up.
void collect_joints(Instance& node, std::map<std::string, Instance*>& out) {
    for (const auto& c : node.children()) {
        if (c->is_a("Motor6D"))
            if (Instance* part1 = read<InstanceRef>(*c, "Part1", {}).get()) out.emplace(part1->name(), c.get());
        collect_joints(*c, out);
    }
}

void collect_motors(Instance& node, std::vector<Instance*>& out) {
    for (const auto& c : node.children()) {
        if (c->is_a("Motor6D")) out.push_back(c.get());
        collect_motors(*c, out);
    }
}

}  // namespace

Animator::Animator(const std::shared_ptr<Instance>& animator) : animator_(animator) {}

std::shared_ptr<Track> Animator::load(Instance& animation, std::shared_ptr<const Clip> clip) {
    // Let go of tracks nothing can play again: not playing, and nobody else
    // holds them or their instance (a script, or a signal a script holds).
    std::erase_if(tracks_, [](const std::shared_ptr<Track>& t) {
        return !t->playing && !t->fading_out && t.use_count() == 1 && t->instance.use_count() == 1;
    });
    if (tracks_.size() >= kMaxTracks)
        throw Error("This Animator already has " + std::to_string(kMaxTracks) +
                    " AnimationTracks loaded; stop or drop some before loading more");
    auto t = std::make_shared<Track>();
    t->clip = clip ? std::move(clip) : std::make_shared<const Clip>();
    t->instance = Instance::create("AnimationTrack", Access::Engine);
    Instance& i = *t->instance;
    write(i, "Name", animation.name());
    write(i, "Animation", InstanceRef(&animation));
    write(i, "Length", t->clip->length);
    write(i, "Looped", t->clip->loop);
    EnumValue priority = read<EnumValue>(i, "Priority", {});
    priority.value = t->clip->priority;
    write(i, "Priority", priority);
    tracks_.push_back(t);
    return t;
}

std::shared_ptr<Track> Animator::find(const Instance& track_instance) const {
    for (const auto& t : tracks_)
        if (t->instance.get() == &track_instance) return t;
    return nullptr;
}

void Animator::play(Track& t, double fade, double weight, double speed) {
    const bool starting = !t.playing;
    t.playing = true;
    t.fading_out = false;
    t.target = std::max(0.0, weight);
    t.fade_rate = fade_rate(t.weight, t.target, fade);
    t.speed = speed;
    Instance& i = *t.instance;
    // UNVERIFIED: a track that is already playing keeps its place and only
    // takes the new weight and speed; a stopped one starts over.
    if (starting) {
        t.fresh = true;
        write(i, "TimePosition", 0.0);
    }
    write(i, "IsPlaying", true);
    write(i, "Speed", speed);
    write(i, "WeightTarget", t.target);
    if (starting) animation_played.fire(InstanceRef(t.instance));
}

void Animator::stop(Track& t, double fade) {
    if (!t.playing) return;
    halt(t, fade);
    t.stopped.fire();
}

void Animator::halt(Track& t, double fade) {
    t.playing = false;
    t.fading_out = true;
    t.target = 0;
    t.fade_rate = fade_rate(t.weight, 0, fade);
    write(*t.instance, "IsPlaying", false);
    write(*t.instance, "WeightTarget", 0.0);
}

void Animator::adjust_weight(Track& t, double weight, double fade) {
    t.target = std::max(0.0, weight);
    t.fade_rate = fade_rate(t.weight, t.target, fade);
    write(*t.instance, "WeightTarget", t.target);
}

void Animator::adjust_speed(Track& t, double speed) {
    t.speed = speed;
    write(*t.instance, "Speed", speed);
}

std::vector<std::shared_ptr<Track>> Animator::playing_tracks() const {
    std::vector<std::shared_ptr<Track>> out;
    for (const auto& t : tracks_)
        if (t->playing) out.push_back(t);
    return out;
}

void Animator::step(double dt) {
    std::shared_ptr<Instance> self = animator_.lock();
    if (!self) return;
    // Handlers run scripts, which may play, stop or load tracks; they wait
    // until every track has moved and every joint is written.
    std::vector<std::function<void()>> events;

    // ---- advance time and weight
    const std::vector<std::shared_ptr<Track>> tracks = tracks_;
    for (const auto& tp : tracks) {
        Track& t = *tp;
        if (!t.playing && !t.fading_out) continue;
        Instance& i = *t.instance;
        if (t.weight != t.target) {
            const double step = t.fade_rate * dt;
            t.weight = t.weight < t.target ? std::min(t.target, t.weight + step) : std::max(t.target, t.weight - step);
            write(i, "WeightCurrent", t.weight);
        }
        if (t.fading_out && t.weight <= 0) {
            t.fading_out = false;
            events.push_back([tp] { tp->ended.fire(); });
            continue;
        }
        const double length = t.clip->length;
        if (length <= 0) continue;  // nothing to move through (or a clip that failed to load)
        const double before = read<double>(i, "TimePosition", 0);  // scripts may have set it
        double now = before + dt * t.speed;
        const bool looped = read<bool>(i, "Looped", false);
        // Events between `from` (exclusive, unless the track just started)
        // and `to` (inclusive), while moving forward.
        auto pass = [&](double from, double to, bool from_inclusive) {
            if (!t.playing) return;
            for (const auto& k : t.clip->keyframes)
                if ((k.time > from || (from_inclusive && k.time == from)) && k.time <= to && k.name != "Keyframe")
                    events.push_back([tp, name = k.name] { tp->keyframe_reached.fire(name); });
            for (const auto& m : t.clip->markers)
                if ((m.time > from || (from_inclusive && m.time == from)) && m.time <= to)
                    events.push_back([tp, m] { tp->marker_reached.fire(m.name, m.value); });
        };
        if (now >= length && t.speed > 0) {
            pass(before, length, t.fresh);
            if (looped && t.playing) {
                now = std::fmod(now, length);
                pass(0, now, true);
                events.push_back([tp] { tp->did_loop.fire(); });
            } else {
                now = length;
                // UNVERIFIED: a clip that does not loop holds its last pose
                // and fades out over the default Stop time.
                if (t.playing) {
                    halt(t, 0.1);
                    events.push_back([tp] { tp->stopped.fire(); });
                }
            }
        } else if (now < 0) {
            now = looped && t.playing ? std::fmod(now, length) + length : 0;
            if (looped && t.playing) events.push_back([tp] { tp->did_loop.fire(); });
            else if (t.playing) {
                halt(t, 0.1);
                events.push_back([tp] { tp->stopped.fire(); });
            }
        } else if (t.speed > 0) {
            pass(before, now, t.fresh);
        }
        t.fresh = false;
        write(i, "TimePosition", now);
    }

    // ---- blend per joint and write Transform
    Instance* rig = self->parent() ? self->parent()->parent() : nullptr;
    std::vector<std::weak_ptr<Instance>> posed;
    if (rig) {
        std::map<std::string, Instance*> joints;
        collect_joints(*rig, joints);
        struct Part {
            int rank;
            double weight;
            CFrame pose;
        };
        std::map<std::string, std::vector<Part>> parts;
        for (const auto& t : tracks_) {
            if (t->weight <= 0) continue;
            const double time = read<double>(*t->instance, "TimePosition", 0);
            const int r = rank(read<EnumValue>(*t->instance, "Priority", {}).value);
            for (const auto& [name, keys] : t->clip->joints)
                if (joints.count(name)) parts[name].push_back({r, t->weight, sample(keys, time)});
        }
        for (auto& [name, list] : parts) {
            // Highest priority first. Tracks of one priority blend by
            // weight; together they take up to all that is left (their
            // summed weight, at most 1), lower priorities share the rest.
            std::stable_sort(list.begin(), list.end(), [](const Part& a, const Part& b) { return a.rank > b.rank; });
            CFrame result;
            double taken = 0, left = 1;
            for (size_t i = 0; i < list.size() && left > 0;) {
                CFrame level;
                double sum = 0;
                const int r = list[i].rank;
                for (; i < list.size() && list[i].rank == r; ++i) {
                    sum += list[i].weight;
                    level = blend(level, list[i].pose, list[i].weight / sum);
                }
                const double share = left * std::min(sum, 1.0);
                taken += share;
                result = blend(result, level, share / taken);
                left -= share;
            }
            // Weight below 1 in total leaves part of the rest pose.
            result = blend(CFrame{}, result, std::min(taken, 1.0));
            Instance* joint = joints.at(name);
            write(*joint, "Transform", result);
            posed.push_back(joint->weak_from_this());
        }
    }
    for (const auto& old : posed_) {
        std::shared_ptr<Instance> joint = old.lock();
        if (!joint) continue;
        bool still = std::any_of(posed.begin(), posed.end(), [&](const auto& w) { return w.lock() == joint; });
        if (!still && !is_identity(read<CFrame>(*joint, "Transform", {}))) write(*joint, "Transform", CFrame{});
    }
    posed_ = std::move(posed);

    for (auto& e : events) e();
}

void pose_parts(Instance& rig) {
    std::vector<Instance*> motors;
    collect_motors(rig, motors);
    std::map<Instance*, Instance*> motor_of;  // Part1 -> its Motor6D
    for (Instance* m : motors)
        if (Instance* p1 = read<InstanceRef>(*m, "Part1", {}).get()) motor_of.emplace(p1, m);
    std::unordered_set<Instance*> done;
    // Places a motor's Part0 first when another motor moves it, so a hand
    // follows the forearm it hangs from. A loop of joints stops at the
    // first motor seen twice.
    std::function<void(Instance*)> place = [&](Instance* m) {
        if (!done.insert(m).second) return;
        Instance* p0 = read<InstanceRef>(*m, "Part0", {}).get();
        Instance* p1 = read<InstanceRef>(*m, "Part1", {}).get();
        if (!p0 || !p1 || p0 == p1 || !read<bool>(*m, "Enabled", true)) return;
        if (auto up = motor_of.find(p0); up != motor_of.end()) place(up->second);
        CFrame cf = geometry::multiply(
            geometry::multiply(geometry::multiply(read<CFrame>(*p0, "CFrame", {}), read<CFrame>(*m, "C0", {})),
                               read<CFrame>(*m, "Transform", {})),
            geometry::inverse(read<CFrame>(*m, "C1", {})));
        write(*p1, "CFrame", cf);
    };
    for (Instance* m : motors) place(m);
}

}  // namespace goblocks::animation
