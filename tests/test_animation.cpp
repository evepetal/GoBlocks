// Tests for engine/animation: reading KeyframeSequences, easing, and the
// Animator blending tracks into Motor6D.Transform.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../engine/animation/animator.hpp"
#include "../engine/animation/clip.hpp"
#include "../engine/formats/files.hpp"
#include "../engine/geometry/cframe_math.hpp"
#include "check.hpp"

using namespace goblocks;
using namespace goblocks::animation;
using namespace goblocks::geometry;

namespace {

std::shared_ptr<Instance> make(const char* cls, Instance* parent, const char* name = nullptr) {
    auto i = Instance::create(cls, Access::Engine);
    if (name) i->set("Name", std::string(name), Access::Engine);
    if (parent) i->set_parent(parent);
    return i;
}

CFrame at(float x, float y, float z) {
    CFrame c;
    c.pos = {x, y, z};
    return c;
}

CFrame cframe(const Instance& i, const char* prop) { return std::get<CFrame>(i.get(prop, Access::Engine)); }

bool near(Vector3 a, Vector3 b, float eps = 1e-4f) { return geometry::length(a - b) <= eps; }

// A keyframe at `time` posing Arm at `arm`, under a hierarchy-only Torso
// pose (Weight 0), as the editor nests them.
std::shared_ptr<Instance> keyframe(Instance& seq, double time, CFrame arm, const char* name = "Keyframe") {
    auto kf = make("Keyframe", &seq, name);
    kf->set("Time", time, Access::Engine);
    auto torso = make("Pose", kf.get(), "Torso");
    torso->set("Weight", 0.0, Access::Engine);
    auto pose = make("Pose", torso.get(), "Arm");
    pose->set("CFrame", arm, Access::Engine);
    return kf;
}

// Arm moves from rest to 2 studs up over one second; a marker at the end
// and a named keyframe (no poses) half way.
std::shared_ptr<Instance> rising_sequence() {
    auto seq = make("KeyframeSequence", nullptr);
    keyframe(*seq, 0, CFrame{});
    auto end = keyframe(*seq, 1, at(0, 2, 0));
    auto marker = make("KeyframeMarker", end.get(), "Hit");
    marker->set("Value", std::string("x"), Access::Engine);
    auto mid = make("Keyframe", seq.get(), "Mid");
    mid->set("Time", 0.5, Access::Engine);
    return seq;
}

// A clip holding Arm at one place.
std::shared_ptr<const Clip> still(CFrame arm) {
    auto seq = make("KeyframeSequence", nullptr);
    keyframe(*seq, 0, arm);
    keyframe(*seq, 1, arm);
    return std::make_shared<const Clip>(clip_from_sequence(*seq));
}

struct Rig {
    std::shared_ptr<Instance> model, torso, arm, motor, animator, animation;
};

Rig make_rig() {
    Rig r;
    r.model = make("Model", nullptr, "Rig");
    r.torso = make("Part", r.model.get(), "Torso");
    r.arm = make("Part", r.model.get(), "Arm");
    r.motor = make("Motor6D", r.torso.get(), "Shoulder");
    r.motor->set("Part0", InstanceRef(r.torso), Access::Engine);
    r.motor->set("Part1", InstanceRef(r.arm), Access::Engine);
    r.motor->set("C0", at(1.5f, 0, 0), Access::Engine);
    auto humanoid = make("Humanoid", r.model.get());
    r.animator = make("Animator", humanoid.get());
    r.animation = make("Animation", nullptr, "Rise");
    return r;
}

void test_clip_reading() {
    Clip c = clip_from_sequence(*rising_sequence());
    CHECK_NEAR(c.length, 1, 1e-9);
    CHECK(c.joints.size() == 1);  // the Weight 0 Torso pose is not a key
    CHECK(c.joints.count("Arm") && c.joints["Arm"].size() == 2);
    CHECK(c.markers.size() == 1 && c.markers[0].name == "Hit" && c.markers[0].value == "x");
    CHECK(c.keyframes.size() == 3 && c.keyframes[1].name == "Mid");
    CHECK(c.loop);  // KeyframeSequence.Loop defaults to true
    CHECK(c.priority == 2);
    CHECK(near(sample(c.joints["Arm"], 0.5).pos, {0, 1, 0}));
    CHECK(near(sample(c.joints["Arm"], -1).pos, {0, 0, 0}));  // held before the first key
    CHECK(near(sample(c.joints["Arm"], 5).pos, {0, 2, 0}));   // and after the last
}

void test_easing() {
    for (int style = 0; style <= 5; ++style)
        for (int dir = 0; dir <= 2; ++dir) {
            CHECK_NEAR(ease(style, dir, 0), 0, 1e-6);
            if (style != 1) CHECK_NEAR(ease(style, dir, 1), 1, 1e-3);
        }
    CHECK_NEAR(ease(1, 0, 0.99), 0, 0);       // Constant holds until the next key
    CHECK_NEAR(ease(5, 2, 0.5), 0.5, 1e-9);   // InOut is half way at the middle
    CHECK(ease(5, 0, 0.25) < 0.25);           // CubicV2 In starts slowly
    CHECK(ease(3, 0, 0.25) > 0.25);           // legacy Cubic In runs the other way
    // Rotations take the short way round.
    CFrame a, b;
    b.rot = {-1, 0, 0, 0, 1, 0, 0, 0, -1};  // half a turn about Y
    CFrame mid = blend(a, b, 0.5);
    CHECK_NEAR(mid.rot[4], 1, 1e-5);         // Y axis untouched
    CHECK_NEAR(std::fabs(mid.rot[0]), 0, 1e-5);
}

void test_play_and_events() {
    Rig r = make_rig();
    Animator a(r.animator);
    auto clip = std::make_shared<const Clip>(clip_from_sequence(*rising_sequence()));
    auto track = a.load(*r.animation, clip);
    Instance& ti = *track->instance;
    CHECK(ti.name() == "Rise");
    CHECK_NEAR(std::get<double>(ti.get("Length")), 1, 1e-9);
    ti.set("Looped", false);

    std::vector<std::string> seen;
    int played = 0;
    a.animation_played.connect([&](const InstanceRef& t) { played += t.get() == &ti; });
    track->keyframe_reached.connect([&](const std::string& n) { seen.push_back("kf " + n); });
    track->marker_reached.connect([&](const std::string& n, const std::string& v) { seen.push_back(n + " " + v); });
    track->stopped.connect([&] { seen.push_back("stopped"); });
    track->ended.connect([&] { seen.push_back("ended"); });

    a.play(*track, 0, 1, 1);
    CHECK(played == 1);
    CHECK(std::get<bool>(ti.get("IsPlaying")));
    CHECK(a.playing_tracks().size() == 1);
    a.step(0.5);
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 1, 0}));
    CHECK(seen.size() == 1 && seen[0] == "kf Mid");
    a.step(0.6);  // past the end: the marker, then it stops
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 2, 0}));
    CHECK(seen.size() == 3 && seen[1] == "Hit x" && seen[2] == "stopped");
    CHECK(!std::get<bool>(ti.get("IsPlaying")));
    a.step(0.05);  // fading out over 0.1 s
    CHECK(seen.size() == 3);
    a.step(0.1);
    CHECK(seen.size() == 4 && seen[3] == "ended");
    a.step(0.01);  // nothing moves the joint any more: back to rest
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 0, 0}));

    // Looping wraps the time and says so.
    int loops = 0;
    track->did_loop.connect([&] { ++loops; });
    ti.set("Looped", true);
    a.play(*track, 0, 1, 2);  // double speed
    a.step(0.75);             // 1.5 s of clip
    CHECK(loops == 1);
    CHECK_NEAR(std::get<double>(ti.get("TimePosition")), 0.5, 1e-9);
}

void test_priority_and_weight() {
    Rig r = make_rig();
    Animator a(r.animator);
    auto up = a.load(*r.animation, still(at(0, 2, 0)));
    auto side = a.load(*r.animation, still(at(0, 0, 2)));
    up->instance->set("Priority", EnumValue{"AnimationPriority", 2});    // Action
    side->instance->set("Priority", EnumValue{"AnimationPriority", 0});  // Idle
    a.play(*up, 0, 1, 1);
    a.play(*side, 0, 1, 1);
    a.step(0.1);
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 2, 0}));  // full weight above wins
    a.adjust_weight(*up, 0.5, 0);
    a.step(0.1);
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 1, 1}));  // half each
    // Core is the lowest priority even though its value is 1000.
    side->instance->set("Priority", EnumValue{"AnimationPriority", 1000});
    a.adjust_weight(*up, 1, 0);
    a.step(0.1);
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 2, 0}));
    // Same priority: blended by weight.
    side->instance->set("Priority", EnumValue{"AnimationPriority", 2});
    a.step(0.1);
    CHECK(near(cframe(*r.motor, "Transform").pos, {0, 1, 1}));
    // A fade takes its time.
    a.stop(*side, 0.2);
    a.step(0.1);
    CHECK_NEAR(side->weight, 0.5, 1e-9);
    CHECK_NEAR(std::get<double>(side->instance->get("WeightCurrent")), 0.5, 1e-9);
}

void test_pose_parts() {
    Rig r = make_rig();
    r.torso->set("CFrame", at(10, 0, 0));
    r.motor->set("C1", at(0, 1, 0));
    r.motor->set("Transform", at(0, 0, 3));
    pose_parts(*r.model);
    // Torso * C0 * Transform * inverse(C1)
    CHECK(near(cframe(*r.arm, "CFrame").pos, {11.5f, -1, 3}));
}

void test_load_clip() {
    auto path = std::filesystem::temp_directory_path() / "goblocks_test_animation.gbmx";
    auto seq = rising_sequence();
    Instance* roots[] = {seq.get()};
    formats::save_file(path, roots);
    std::string error;
    auto clip = load_clip(path.string(), error);
    CHECK(clip && clip->joints.count("Arm") && error.empty());
    CHECK(load_clip("file://" + path.string(), error) != nullptr);
    std::filesystem::remove(path);
    CHECK(load_clip(path.string(), error) == nullptr && !error.empty());
    CHECK(load_clip("rbxassetid://507766388", error) == nullptr);  // needs Roblox's servers
    CHECK(load_clip("", error) == nullptr);
}

}  // namespace

int main() {
    test_clip_reading();
    test_easing();
    test_play_and_events();
    test_priority_and_weight();
    test_pose_parts();
    test_load_clip();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
